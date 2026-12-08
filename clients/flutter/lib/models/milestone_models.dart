import 'dart:convert';

class CreatorMilestone {
  const CreatorMilestone({
    required this.id,
    required this.creatorId,
    required this.milestoneKey,
    required this.headline,
    required this.subtitle,
    this.metadata = const <String, dynamic>{},
    this.unlockedAtUtc = '',
  });

  final String id;
  final String creatorId;
  final String milestoneKey;
  final String headline;
  final String subtitle;
  final Map<String, dynamic> metadata;
  final String unlockedAtUtc;

  String get packId => (metadata['pack_id'] as String?) ?? '';
  String get title => (metadata['title'] as String?) ?? '';
  int get rank => (metadata['rank'] as num?)?.toInt() ?? 0;

  factory CreatorMilestone.fromJson(Map<String, dynamic> json) {
    Map<String, dynamic> parsedMeta = const <String, dynamic>{};
    final rawMeta = json['metadata_json'];
    if (rawMeta is String && rawMeta.trim().isNotEmpty) {
      try {
        final decoded = jsonDecode(rawMeta);
        if (decoded is Map<String, dynamic>) {
          parsedMeta = decoded;
        }
      } catch (_) {}
    } else if (json['metadata'] is Map<String, dynamic>) {
      parsedMeta = json['metadata'] as Map<String, dynamic>;
    }

    final key = (json['milestone_key'] as String?) ?? '';
    final headline = (json['headline'] as String?) ?? 'MILESTONE UNLOCKED';
    final subtitle = (json['subtitle'] as String?) ?? '';
    return CreatorMilestone(
      id: (json['id'] as String?) ?? '',
      creatorId: (json['creator_id'] as String?) ?? '',
      milestoneKey: key,
      headline: headline,
      subtitle: subtitle,
      metadata: parsedMeta,
      unlockedAtUtc: (json['unlocked_at_utc'] as String?) ?? '',
    );
  }
}
