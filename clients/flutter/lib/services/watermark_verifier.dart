import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import '../models/relay_models.dart';

/// Pure-Dart implementation of `libcore/src/watermark.cpp`:
/// - Genuine BLAKE3 `derive_key("KAARBIT_AUDIO_WATERMARK_V1_PN_SEED", [])`
/// - SplitMix64 deterministic pseudorandom chip sequence
/// - RIFF/WAVE 16-bit PCM parser (`fmt ` + `data`)
/// - 3rd-order pre-whitening matched filter `[+1, -3, +3, -1]` winsorized to `[-256, 256]`
/// - 192-bit payload `[4B "KARB"][16B ReceiptID UUID][4B IEEE CRC-32]`
class WatermarkVerifier {
  WatermarkVerifier._();

  static const List<int> _watermarkMagic = <int>[0x4B, 0x41, 0x52, 0x42]; // KARB
  static const List<int> _mediaWmMagic = <int>[
    0x4B, 0x41, 0x52, 0x42, 0x57, 0x4D, 0x30, 0x31,
  ]; // KARBWM01
  static const int _mediaWmPayloadBytes = 36; // 8B magic + 16B UUID + 4B CRC32 + 8B BLAKE3 MAC
  static const String _mediaWmMacContext = 'KAARBIT_MEDIA_WATERMARK_V1_MAC';
  static const int _payloadBytes = 24; // 4 + 16 + 4
  static const int _payloadBits = _payloadBytes * 8; // 192
  static const int _watermarkAmplitude = 6;
  static const String _pnContext = 'KAARBIT_AUDIO_WATERMARK_V1_PN_SEED';

  static const List<String> videoExtensions = <String>[
    'mp4', 'mkv', 'webm', 'mov', 'avi', 'm4v',
  ];

  static const List<String> audioExtensions = <String>[
    'mp3', 'flac', 'wav', 'aac', 'ogg', 'm4a', 'opus', 'aiff', 'aif',
  ];

  static const List<String> supportedExtensions = <String>[
    ...videoExtensions,
    ...audioExtensions,
  ];

  static Future<WatermarkCheckResult> verifyFile(String filePath) async {
    final trimmed = filePath.trim();
    if (trimmed.isEmpty) {
      return const WatermarkCheckResult(
        checked: true,
        verified: false,
        filePath: '',
        detail: 'No media file selected.',
      );
    }

    final file = File(trimmed);
    if (!await file.exists()) {
      return WatermarkCheckResult(
        checked: true,
        verified: false,
        filePath: trimmed,
        detail: 'File does not exist: $trimmed',
      );
    }

    try {
      final ext = _lowerExtension(trimmed);
      if (ext == 'wav') {
        final bytes = await file.readAsBytes();
        final dspResult = verifyBytes(bytes, filePath: trimmed);
        if (dspResult.verified) {
          return dspResult;
        }
        final containerResult = _verifyMediaContainerBytes(bytes, filePath: trimmed);
        if (containerResult != null) {
          return containerResult;
        }
        return dspResult;
      }

      // Fast window scan for video & non-WAV audio (avoids reading multi-GB videos into RAM).
      final length = await file.length();
      if (length <= 0) {
        return WatermarkCheckResult(
          checked: true,
          verified: false,
          filePath: trimmed,
          detail: 'Media file is empty.',
        );
      }

      const scanWindow = 64 * 1024;
      final raf = await file.open(mode: FileMode.read);
      try {
        final tailLen = length < scanWindow ? length : scanWindow;
        await raf.setPosition(length - tailLen);
        final tailBytes = await raf.read(tailLen);
        final fromTail = _verifyMediaContainerBytes(tailBytes, filePath: trimmed);
        if (fromTail != null) {
          return fromTail;
        }

        if (length > scanWindow) {
          await raf.setPosition(0);
          final headBytes = await raf.read(scanWindow);
          final fromHead = _verifyMediaContainerBytes(headBytes, filePath: trimmed);
          if (fromHead != null) {
            return fromHead;
          }
        }
      } finally {
        await raf.close();
      }

      return WatermarkCheckResult(
        checked: true,
        verified: false,
        filePath: trimmed,
        detail: supportedExtensions.contains(ext)
            ? 'Unverified / No valid KAARBIT provenance watermark found.'
            : 'Unsupported or unverified media file (.$ext).',
      );
    } catch (e) {
      return WatermarkCheckResult(
        checked: true,
        verified: false,
        filePath: trimmed,
        detail: 'Failed to read media file: $e',
      );
    }
  }

  /// Builds an authenticated 36-byte `KARBWM01` provenance payload matching
  /// `libcore/src/watermark.cpp`.
  static Uint8List buildMediaWatermarkPayload(String receiptIdUuid) {
    final uuidBytes = _parseUuid128(receiptIdUuid);
    if (uuidBytes == null) {
      throw ArgumentError('Invalid 128-bit ReceiptID UUID format.');
    }
    final payload = Uint8List(_mediaWmPayloadBytes);
    payload.setRange(0, 8, _mediaWmMagic);
    payload.setRange(8, 24, uuidBytes);
    final crc = _computeCrc32(payload.sublist(0, 24));
    ByteData.sublistView(payload).setUint32(24, crc, Endian.little);
    final mac = _Blake3.deriveKey(_mediaWmMacContext, payload.sublist(0, 28), 8);
    payload.setRange(28, 36, mac);
    return payload;
  }

  static WatermarkCheckResult? _verifyMediaContainerBytes(
    Uint8List buf, {
    required String filePath,
  }) {
    if (buf.length < _mediaWmPayloadBytes) return null;
    final view = ByteData.sublistView(buf);
    for (var pos = buf.length - _mediaWmPayloadBytes; pos >= 0; pos--) {
      var magicOk = true;
      for (var i = 0; i < 8; i++) {
        if (buf[pos + i] != _mediaWmMagic[i]) {
          magicOk = false;
          break;
        }
      }
      if (!magicOk) continue;

      final expectedCrc = _computeCrc32(buf.sublist(pos, pos + 24));
      final actualCrc = view.getUint32(pos + 24, Endian.little);
      if (expectedCrc != actualCrc) continue;

      final expectedMac = _Blake3.deriveKey(
        _mediaWmMacContext,
        buf.sublist(pos, pos + 28),
        8,
      );
      var macOk = true;
      for (var i = 0; i < 8; i++) {
        if (buf[pos + 28 + i] != expectedMac[i]) {
          macOk = false;
          break;
        }
      }
      if (!macOk) continue;

      final receiptId = _formatUuid128(buf.sublist(pos + 8, pos + 24));
      final ext = _lowerExtension(filePath);
      final isVideo = videoExtensions.contains(ext);
      return WatermarkCheckResult(
        checked: true,
        verified: true,
        filePath: filePath,
        receiptId: receiptId,
        detail: isVideo
            ? 'Verified 128-bit ReceiptID watermark (Video Container Fingerprint).'
            : 'Verified 128-bit ReceiptID watermark (Audio Provenance Fingerprint).',
      );
    }
    return null;
  }

  static String _lowerExtension(String path) {
    final dot = path.lastIndexOf('.');
    if (dot < 0 || dot + 1 >= path.length) return '';
    return path.substring(dot + 1).toLowerCase();
  }

  static WatermarkCheckResult verifyBytes(
    Uint8List wavBytes, {
    String filePath = '',
  }) {
    final parsed = _parseWavLayout(wavBytes);
    if (parsed.error != null) {
      return WatermarkCheckResult(
        checked: true,
        verified: false,
        filePath: filePath,
        detail: parsed.error!,
      );
    }

    final layout = parsed.layout!;
    final bytesPerFrame = layout.numChannels * 2;
    final totalFrames = layout.dataSize ~/ bytesPerFrame;
    final blockCount = totalFrames ~/ 4;
    final totalChips = blockCount * layout.numChannels;
    if (totalChips < _payloadBits) {
      return WatermarkCheckResult(
        checked: true,
        verified: false,
        filePath: filePath,
        detail: 'WAV audio is too short to contain 192-bit watermark payload.',
      );
    }

    final scores = Float64List(_payloadBits);
    final pn = _DeterministicPnGen();
    final dataView = ByteData.sublistView(wavBytes);
    final base = layout.dataOffset;
    final chCount = layout.numChannels;

    var chipIdx = 0;
    for (var blk = 0; blk < blockCount; blk++) {
      final f0 = blk * 4;
      for (var ch = 0; ch < chCount; ch++) {
        final bitIdx = chipIdx % _payloadBits;
        final pnSign = pn.nextSign();

        final o0 = base + ((f0 + 0) * chCount + ch) * 2;
        final o1 = base + ((f0 + 1) * chCount + ch) * 2;
        final o2 = base + ((f0 + 2) * chCount + ch) * 2;
        final o3 = base + ((f0 + 3) * chCount + ch) * 2;

        final x0 = dataView.getInt16(o0, Endian.little);
        final x1 = dataView.getInt16(o1, Endian.little);
        final x2 = dataView.getInt16(o2, Endian.little);
        final x3 = dataView.getInt16(o3, Endian.little);

        final filtered = x0 - (3 * x1) + (3 * x2) - x3;
        final winsorized = filtered.clamp(-256, 256).toDouble();
        scores[bitIdx] += winsorized * pnSign.toDouble();
        chipIdx++;
      }
    }

    final decoded = Uint8List(_payloadBytes);
    for (var b = 0; b < _payloadBits; b++) {
      if (scores[b] >= 0.0) {
        decoded[b ~/ 8] |= (1 << (b % 8));
      }
    }

    for (var i = 0; i < 4; i++) {
      if (decoded[i] != _watermarkMagic[i]) {
        return WatermarkCheckResult(
          checked: true,
          verified: false,
          filePath: filePath,
          detail: 'Unverified / No valid KAARBIT watermark magic found.',
        );
      }
    }

    final expectedCrc = _computeCrc32(decoded.sublist(0, 20));
    final actualCrc = ByteData.sublistView(decoded).getUint32(20, Endian.little);
    if (expectedCrc != actualCrc) {
      return WatermarkCheckResult(
        checked: true,
        verified: false,
        filePath: filePath,
        detail: 'Extracted watermark CRC-32 verification failed.',
      );
    }

    final receiptId = _formatUuid128(decoded.sublist(4, 20));
    return WatermarkCheckResult(
      checked: true,
      verified: true,
      filePath: filePath,
      receiptId: receiptId,
      detail: 'Verified 128-bit ReceiptID watermark.',
    );
  }

  /// Embeds a 192-bit KAARBIT watermark into 16-bit PCM WAV bytes (mirror of
  /// `embed_wav_watermark` in `libcore/src/watermark.cpp`).
  static Uint8List embedWavWatermarkBytes(
    Uint8List inputWavBytes,
    String receiptIdUuid,
  ) {
    final uuidBytes = _parseUuid128(receiptIdUuid);
    if (uuidBytes == null) {
      throw ArgumentError('Invalid 128-bit ReceiptID UUID format.');
    }

    final out = Uint8List.fromList(inputWavBytes);
    final parsed = _parseWavLayout(out);
    if (parsed.error != null) {
      throw ArgumentError(parsed.error);
    }

    final layout = parsed.layout!;
    final bytesPerFrame = layout.numChannels * 2;
    final totalFrames = layout.dataSize ~/ bytesPerFrame;
    final blockCount = totalFrames ~/ 4;
    if (blockCount * layout.numChannels < _payloadBits) {
      throw ArgumentError('WAV audio is too short to embed 192-bit watermark.');
    }

    final payload = Uint8List(_payloadBytes);
    payload.setRange(0, 4, _watermarkMagic);
    payload.setRange(4, 20, uuidBytes);
    final crc = _computeCrc32(payload.sublist(0, 20));
    ByteData.sublistView(payload).setUint32(20, crc, Endian.little);

    final bitSigns = Int32List(_payloadBits);
    for (var b = 0; b < _payloadBits; b++) {
      final isOne = ((payload[b ~/ 8] >> (b % 8)) & 1) != 0;
      bitSigns[b] = isOne ? 1 : -1;
    }

    final pn = _DeterministicPnGen();
    final view = ByteData.sublistView(out);
    final base = layout.dataOffset;
    final chCount = layout.numChannels;

    var chipIdx = 0;
    for (var blk = 0; blk < blockCount; blk++) {
      final f0 = blk * 4;
      for (var ch = 0; ch < chCount; ch++) {
        final bitIdx = chipIdx % _payloadBits;
        final pnSign = pn.nextSign();
        final delta = bitSigns[bitIdx] * pnSign * _watermarkAmplitude;

        final o0 = base + ((f0 + 0) * chCount + ch) * 2;
        final o1 = base + ((f0 + 1) * chCount + ch) * 2;
        final o2 = base + ((f0 + 2) * chCount + ch) * 2;
        final o3 = base + ((f0 + 3) * chCount + ch) * 2;

        final x0 = view.getInt16(o0, Endian.little);
        final x1 = view.getInt16(o1, Endian.little);
        final x2 = view.getInt16(o2, Endian.little);
        final x3 = view.getInt16(o3, Endian.little);

        view.setInt16(o0, (x0 + delta).clamp(-32768, 32767), Endian.little);
        view.setInt16(o1, (x1 - delta).clamp(-32768, 32767), Endian.little);
        view.setInt16(o2, (x2 + delta).clamp(-32768, 32767), Endian.little);
        view.setInt16(o3, (x3 - delta).clamp(-32768, 32767), Endian.little);
        chipIdx++;
      }
    }
    return out;
  }

  static _WavParseResult _parseWavLayout(Uint8List bytes) {
    if (bytes.length < 44) {
      return const _WavParseResult(error: 'WAV file is too small (< 44 bytes).');
    }
    if (bytes[0] != 0x52 ||
        bytes[1] != 0x49 ||
        bytes[2] != 0x46 ||
        bytes[3] != 0x46 ||
        bytes[8] != 0x57 ||
        bytes[9] != 0x41 ||
        bytes[10] != 0x56 ||
        bytes[11] != 0x45) {
      return const _WavParseResult(error: 'Not a valid RIFF/WAVE file.');
    }

    final view = ByteData.sublistView(bytes);
    var foundFmt = false;
    var foundData = false;
    var audioFormat = 0;
    var numChannels = 0;
    var sampleRate = 0;
    var bitsPerSample = 0;
    var dataOffset = 0;
    var dataSize = 0;

    var pos = 12;
    while (pos + 8 <= bytes.length) {
      final chunkId = String.fromCharCodes(bytes.sublist(pos, pos + 4));
      final chunkSize = view.getUint32(pos + 4, Endian.little);
      pos += 8;

      if (pos + chunkSize > bytes.length) {
        return const _WavParseResult(
          error: 'Truncated RIFF chunk in WAV file.',
        );
      }

      if (chunkId == 'fmt ') {
        if (chunkSize < 16) {
          return const _WavParseResult(error: 'WAV fmt chunk is too small.');
        }
        audioFormat = view.getUint16(pos, Endian.little);
        numChannels = view.getUint16(pos + 2, Endian.little);
        sampleRate = view.getUint32(pos + 4, Endian.little);
        bitsPerSample = view.getUint16(pos + 14, Endian.little);
        foundFmt = true;
      } else if (chunkId == 'data') {
        dataOffset = pos;
        dataSize = chunkSize;
        foundData = true;
        break;
      }

      pos += chunkSize;
      if ((chunkSize & 1) != 0 && pos < bytes.length) {
        pos++;
      }
    }

    if (!foundFmt || !foundData) {
      return const _WavParseResult(
        error: 'WAV file missing fmt or data chunk.',
      );
    }
    if (audioFormat != 1 || bitsPerSample != 16 || numChannels == 0) {
      return const _WavParseResult(
        error: 'WAV watermarker requires uncompressed 16-bit PCM audio.',
      );
    }

    return _WavParseResult(
      layout: _WavLayout(
        audioFormat: audioFormat,
        numChannels: numChannels,
        sampleRate: sampleRate,
        bitsPerSample: bitsPerSample,
        dataOffset: dataOffset,
        dataSize: dataSize,
      ),
    );
  }

  static int _computeCrc32(Uint8List data) {
    var crc = 0xFFFFFFFF;
    for (final b in data) {
      crc ^= b;
      for (var bit = 0; bit < 8; bit++) {
        if ((crc & 1) != 0) {
          crc = (crc >>> 1) ^ 0xEDB88320;
        } else {
          crc >>>= 1;
        }
      }
    }
    return (~crc) & 0xFFFFFFFF;
  }

  static Uint8List? _parseUuid128(String uuid) {
    if (uuid.length != 36) return null;
    final out = Uint8List(16);
    var outIdx = 0;
    for (var i = 0; i < 36;) {
      if (i == 8 || i == 13 || i == 18 || i == 23) {
        if (uuid[i] != '-') return null;
        i++;
        continue;
      }
      if (i + 1 >= 36 || outIdx >= 16) return null;
      final hi = int.tryParse(uuid[i], radix: 16);
      final lo = int.tryParse(uuid[i + 1], radix: 16);
      if (hi == null || lo == null) return null;
      out[outIdx++] = (hi << 4) | lo;
      i += 2;
    }
    return outIdx == 16 ? out : null;
  }

  static String _formatUuid128(Uint8List bytes) {
    final buf = StringBuffer();
    for (var i = 0; i < 16; i++) {
      if (i == 4 || i == 6 || i == 8 || i == 10) {
        buf.write('-');
      }
      buf.write(bytes[i].toRadixString(16).padLeft(2, '0'));
    }
    return buf.toString();
  }
}

class _WavLayout {
  const _WavLayout({
    required this.audioFormat,
    required this.numChannels,
    required this.sampleRate,
    required this.bitsPerSample,
    required this.dataOffset,
    required this.dataSize,
  });

  final int audioFormat;
  final int numChannels;
  final int sampleRate;
  final int bitsPerSample;
  final int dataOffset;
  final int dataSize;
}

class _WavParseResult {
  const _WavParseResult({this.layout, this.error});

  final _WavLayout? layout;
  final String? error;
}

class _DeterministicPnGen {
  _DeterministicPnGen() {
    final seedBytes = _Blake3.deriveKey(
      WatermarkVerifier._pnContext,
      Uint8List(0),
      8,
    );
    var s = 0;
    for (var i = 0; i < 8; i++) {
      s |= (seedBytes[i] & 0xFF) << (i * 8);
    }
    _state = s;
  }

  int _state = 0;
  int _word = 0;
  int _bitsLeft = 0;

  int nextSign() {
    if (_bitsLeft == 0) {
      _word = _nextU64();
      _bitsLeft = 64;
    }
    final sign = ((_word & 1) != 0) ? 1 : -1;
    _word >>>= 1;
    _bitsLeft--;
    return sign;
  }

  int _nextU64() {
    _state = _state + 0x9E3779B97F4A7C15;
    var z = _state;
    z = (z ^ (z >>> 30)) * 0xBF58476D1CE4E5B9;
    z = (z ^ (z >>> 27)) * 0x94D049BB133111EB;
    return z ^ (z >>> 31);
  }
}

/// Pure-Dart BLAKE3 single-chunk / derive_key implementation matching RFC/reference
/// BLAKE3 specification for `blake3_hasher_init_derive_key`.
class _Blake3 {
  static const List<int> _iv = <int>[
    0x6A09E667, 0xBB67AE85, 0x3C6EF372, 0xA54FF53A,
    0x510E527F, 0x9B05688C, 0x1F83D9AB, 0x5BE0CD19,
  ];

  static const List<int> _msgPermutation = <int>[
    2, 6, 3, 10, 7, 0, 4, 13, 1, 11, 12, 5, 9, 14, 15, 8,
  ];

  static const int _chunkStart = 1 << 0;
  static const int _chunkEnd = 1 << 1;
  static const int _root = 1 << 3;
  static const int _deriveKeyContext = 1 << 5;
  static const int _deriveKeyMaterial = 1 << 6;

  static Uint8List deriveKey(String context, Uint8List input, int outLen) {
    final contextBytes = Uint8List.fromList(utf8.encode(context));
    final contextKeyWords = _hashShort(
      _iv,
      contextBytes,
      _deriveKeyContext,
    );
    final materialWords = _hashShort(
      contextKeyWords,
      input,
      _deriveKeyMaterial,
    );
    final out = Uint8List(outLen);
    final bd = ByteData.sublistView(out);
    final fullWords = outLen ~/ 4;
    for (var i = 0; i < fullWords; i++) {
      bd.setUint32(i * 4, materialWords[i], Endian.little);
    }
    final rem = outLen % 4;
    if (rem > 0) {
      final w = materialWords[fullWords];
      for (var i = 0; i < rem; i++) {
        out[fullWords * 4 + i] = (w >>> (i * 8)) & 0xFF;
      }
    }
    return out;
  }

  static List<int> _hashShort(
    List<int> keyWords,
    Uint8List input,
    int domainFlag,
  ) {
    final cv = List<int>.from(keyWords);
    var offset = 0;
    final total = input.length;

    if (total == 0) {
      final block = Uint8List(64);
      final out = _compress(
        cv,
        block,
        0,
        0,
        domainFlag | _chunkStart | _chunkEnd | _root,
      );
      return out.sublist(0, 8);
    }

    var blockIdx = 0;
    while (offset < total) {
      final remaining = total - offset;
      final blockLen = remaining > 64 ? 64 : remaining;
      final block = Uint8List(64);
      block.setRange(0, blockLen, input, offset);

      var flags = domainFlag;
      if (blockIdx == 0) flags |= _chunkStart;
      final isLast = offset + blockLen >= total;
      if (isLast) flags |= _chunkEnd | _root;

      final out = _compress(cv, block, 0, blockLen, flags);
      if (isLast) {
        return out.sublist(0, 8);
      }
      for (var i = 0; i < 8; i++) {
        cv[i] = out[i];
      }
      offset += blockLen;
      blockIdx++;
    }
    return cv;
  }

  static List<int> _compress(
    List<int> cv,
    Uint8List blockBytes,
    int counter,
    int blockLen,
    int flags,
  ) {
    final m = List<int>.filled(16, 0);
    final bd = ByteData.sublistView(blockBytes);
    for (var i = 0; i < 16; i++) {
      m[i] = bd.getUint32(i * 4, Endian.little);
    }

    final state = <int>[
      cv[0], cv[1], cv[2], cv[3],
      cv[4], cv[5], cv[6], cv[7],
      _iv[0], _iv[1], _iv[2], _iv[3],
      counter & 0xFFFFFFFF, (counter >>> 32) & 0xFFFFFFFF,
      blockLen & 0xFFFFFFFF, flags & 0xFFFFFFFF,
    ];

    void g(int a, int b, int c, int d, int mx, int my) {
      state[a] = (state[a] + state[b] + mx) & 0xFFFFFFFF;
      state[d] = _rotr32(state[d] ^ state[a], 16);
      state[c] = (state[c] + state[d]) & 0xFFFFFFFF;
      state[b] = _rotr32(state[b] ^ state[c], 12);
      state[a] = (state[a] + state[b] + my) & 0xFFFFFFFF;
      state[d] = _rotr32(state[d] ^ state[a], 8);
      state[c] = (state[c] + state[d]) & 0xFFFFFFFF;
      state[b] = _rotr32(state[b] ^ state[c], 7);
    }

    void round() {
      g(0, 4, 8, 12, m[0], m[1]);
      g(1, 5, 9, 13, m[2], m[3]);
      g(2, 6, 10, 14, m[4], m[5]);
      g(3, 7, 11, 15, m[6], m[7]);
      g(0, 5, 10, 15, m[8], m[9]);
      g(1, 6, 11, 12, m[10], m[11]);
      g(2, 7, 8, 13, m[12], m[13]);
      g(3, 4, 9, 14, m[14], m[15]);
    }

    void permute() {
      final copy = List<int>.from(m);
      for (var i = 0; i < 16; i++) {
        m[i] = copy[_msgPermutation[i]];
      }
    }

    for (var r = 0; r < 7; r++) {
      round();
      if (r < 6) permute();
    }

    for (var i = 0; i < 8; i++) {
      state[i] ^= state[i + 8];
      state[i + 8] ^= cv[i];
    }
    return state;
  }

  static int _rotr32(int x, int n) {
    final u = x & 0xFFFFFFFF;
    return ((u >>> n) | (u << (32 - n))) & 0xFFFFFFFF;
  }
}
