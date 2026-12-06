import 'package:flutter/foundation.dart';
import 'package:shared_preferences/shared_preferences.dart';

import '../models/network_notice.dart';

class NoticeStore extends ChangeNotifier {
  NoticeStore(this._prefs)
      : _dismissedIds =
            (_prefs.getStringList(dismissedIdsKey) ?? const <String>[]).toSet();

  static const String dismissedIdsKey = 'kaarbit_dismissed_notice_ids';

  final SharedPreferences _prefs;
  final Set<String> _dismissedIds;

  Set<String> get dismissedIds => Set<String>.unmodifiable(_dismissedIds);

  List<NetworkNotice> filterAndDeduplicate(List<NetworkNotice> incoming) {
    final seen = <String>{};
    final visible = <NetworkNotice>[];
    for (final notice in incoming) {
      final id = notice.id.trim();
      if (id.isEmpty) continue;
      if (_dismissedIds.contains(id)) continue;
      if (!seen.add(id)) continue;
      visible.add(notice);
    }
    return visible;
  }

  Future<void> dismissNotice(String id) async {
    final trimmed = id.trim();
    if (trimmed.isEmpty) return;
    if (_dismissedIds.add(trimmed)) {
      await _prefs.setStringList(dismissedIdsKey, _dismissedIds.toList());
      notifyListeners();
    }
  }
}
