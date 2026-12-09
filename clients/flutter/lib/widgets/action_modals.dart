import 'package:material_ui/material_ui.dart';

import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';

Future<void> showRateSellerModal({
  required BuildContext context,
  required AppState appState,
  required String receiptId,
  required String packTitle,
}) async {
  var stars = 5;
  final commentCtrl = TextEditingController();
  String? feedback;
  var isError = false;
  var submitting = false;

  await showDialog<void>(
    context: context,
    builder: (ctx) => StatefulBuilder(
      builder: (context, setState) {
        return AlertDialog(
          title: const Text('Rate Seller'),
          content: ConstrainedBox(
            constraints: const BoxConstraints(maxWidth: 400),
            child: SingleChildScrollView(
              child: Column(
                mainAxisSize: MainAxisSize.min,
                crossAxisAlignment: CrossAxisAlignment.start,
                children: <Widget>[
                Text(
                  'Pack: $packTitle',
                  style: const TextStyle(fontWeight: FontWeight.w700),
                ),
                Text(
                  'Receipt: ${receiptId.length > 10 ? '${receiptId.substring(0, 8)}...' : receiptId}',
                  style: const TextStyle(
                    color: KaarbitTheme.textMuted,
                    fontSize: 12,
                  ),
                ),
                const SizedBox(height: 12),
                const Text('Select Star Rating:', style: TextStyle(fontSize: 13)),
                const SizedBox(height: 8),
                Wrap(
                  spacing: 6,
                  runSpacing: 6,
                  children: List<Widget>.generate(5, (idx) {
                    final s = idx + 1;
                    final selected = stars == s;
                    return ChoiceChip(
                      label: Text(
                        '$s Star${s == 1 ? '' : 's'}',
                        style: TextStyle(
                          fontWeight:
                              selected ? FontWeight.w800 : FontWeight.w600,
                          color: selected
                              ? KaarbitTheme.textOnAccent
                              : KaarbitTheme.textMuted,
                        ),
                      ),
                      selected: selected,
                      showCheckmark: false,
                      backgroundColor: KaarbitTheme.chipUnselected,
                      selectedColor: KaarbitTheme.chipSelected,
                      side: BorderSide.none,
                      onSelected: (_) => setState(() => stars = s),
                    );
                  }),
                ),
                const SizedBox(height: 12),
                TextField(
                  controller: commentCtrl,
                  decoration: const InputDecoration(
                    labelText: 'Comment (optional)',
                  ),
                ),
                if (feedback != null) ...<Widget>[
                  const SizedBox(height: 8),
                  Text(
                    feedback!,
                    style: TextStyle(
                      color: isError
                          ? KaarbitTheme.dangerRed
                          : KaarbitTheme.ownedGreen,
                      fontSize: 12,
                    ),
                  ),
                ],
              ],
            ),
          ),
          ),
          actions: <Widget>[
            TextButton(
              onPressed: submitting ? null : () => Navigator.of(ctx).pop(),
              child: const Text('Cancel'),
            ),
            ElevatedButton(
              onPressed: submitting
                  ? null
                  : () async {
                      setState(() {
                        submitting = true;
                        feedback = null;
                      });
                      try {
                        await appState.submitRating(
                          receiptId: receiptId,
                          stars: stars,
                          comment: commentCtrl.text.trim(),
                        );
                        if (ctx.mounted) {
                          Navigator.of(ctx).pop();
                          ScaffoldMessenger.of(context).showSnackBar(
                            SnackBar(
                              content: Text('Rating submitted ($stars stars).'),
                            ),
                          );
                        }
                      } catch (e) {
                        setState(() {
                          submitting = false;
                          isError = true;
                          feedback = e.toString();
                        });
                      }
                    },
              child: Text(submitting ? 'Submitting...' : 'Submit Rating'),
            ),
          ],
        );
      },
    ),
  );
  commentCtrl.dispose();
}

Future<void> showReportAbuseModal({
  required BuildContext context,
  required AppState appState,
  required String targetUserId,
  required String packId,
  required String receiptId,
  required String packTitle,
}) async {
  const categories = <String>[
    'DMCA / Copyright',
    'Corrupt or Fake Media',
    'Fraud / Scam',
    'Harassment / Policy Violation',
  ];
  var selectedCategory = categories.first;
  final detailsCtrl = TextEditingController();
  String? feedback;
  var submitting = false;

  await showDialog<void>(
    context: context,
    builder: (ctx) => StatefulBuilder(
      builder: (context, setState) {
        return AlertDialog(
          title: const Text('Report Abuse'),
          content: ConstrainedBox(
            constraints: const BoxConstraints(maxWidth: 420),
            child: SingleChildScrollView(
              child: Column(
                mainAxisSize: MainAxisSize.min,
                crossAxisAlignment: CrossAxisAlignment.start,
                children: <Widget>[
                Text(
                  'Pack: $packTitle',
                  style: const TextStyle(fontWeight: FontWeight.w700),
                ),
                Text(
                  'Target Seller: ${targetUserId.length > 10 ? '${targetUserId.substring(0, 8)}...' : targetUserId}',
                  style: const TextStyle(
                    color: KaarbitTheme.textMuted,
                    fontSize: 12,
                  ),
                ),
                const SizedBox(height: 12),
                DropdownButtonFormField<String>(
                  initialValue: selectedCategory,
                  decoration: const InputDecoration(labelText: 'Category'),
                  items: categories
                      .map(
                        (c) => DropdownMenuItem<String>(
                          value: c,
                          child: Text(c),
                        ),
                      )
                      .toList(growable: false),
                  onChanged: (v) {
                    if (v != null) setState(() => selectedCategory = v);
                  },
                ),
                const SizedBox(height: 12),
                TextField(
                  controller: detailsCtrl,
                  maxLines: 3,
                  decoration: const InputDecoration(
                    labelText: 'Details',
                    hintText: 'Describe the issue...',
                  ),
                ),
                if (feedback != null) ...<Widget>[
                  const SizedBox(height: 8),
                  Text(
                    feedback!,
                    style: const TextStyle(
                      color: KaarbitTheme.dangerRed,
                      fontSize: 12,
                    ),
                  ),
                ],
              ],
            ),
          ),
          ),
          actions: <Widget>[
            TextButton(
              onPressed: submitting ? null : () => Navigator.of(ctx).pop(),
              child: const Text('Cancel'),
            ),
            ElevatedButton(
              style: ElevatedButton.styleFrom(
                backgroundColor: KaarbitTheme.dangerRed,
              ),
              onPressed: submitting
                  ? null
                  : () async {
                      setState(() {
                        submitting = true;
                        feedback = null;
                      });
                      try {
                        await appState.submitAbuseReport(
                          targetUserId: targetUserId,
                          packId: packId,
                          receiptId: receiptId,
                          category: selectedCategory,
                          details: detailsCtrl.text.trim(),
                        );
                        if (ctx.mounted) {
                          Navigator.of(ctx).pop();
                          ScaffoldMessenger.of(context).showSnackBar(
                            const SnackBar(
                              content: Text(
                                'Abuse report submitted to Trust & Safety.',
                              ),
                            ),
                          );
                        }
                      } catch (e) {
                        setState(() {
                          submitting = false;
                          feedback = e.toString();
                        });
                      }
                    },
              child: Text(submitting ? 'Submitting...' : 'Submit Report'),
            ),
          ],
        );
      },
    ),
  );
  detailsCtrl.dispose();
}

Future<void> showLibraryDeleteModal({
  required BuildContext context,
  required AppState appState,
  required String packId,
  required String packTitle,
  required bool isCreator,
  String artist = '',
  bool isVideo = false,
}) async {
  if (appState.isPackMounted(packId)) {
    ScaffoldMessenger.of(context).showSnackBar(
      const SnackBar(
        content: Text(AppState.mountedDeleteGuardTooltip),
      ),
    );
    return;
  }
  final hasLocal = appState.hasLocalDownloadedCopy(packId);
  var removeLocal = false;
  var deleting = false;

  await showDialog<void>(
    context: context,
    builder: (ctx) => StatefulBuilder(
      builder: (context, setState) {
        return AlertDialog(
          title: const Text('Remove from Library'),
          content: ConstrainedBox(
            constraints: const BoxConstraints(maxWidth: 420),
            child: SingleChildScrollView(
              child: Column(
                mainAxisSize: MainAxisSize.min,
                crossAxisAlignment: CrossAxisAlignment.start,
                children: <Widget>[
                Text(
                  'Pack: $packTitle',
                  style: const TextStyle(fontWeight: FontWeight.w700),
                ),
                const SizedBox(height: 8),
                const Text(
                  'This moves the release to Deleted / Trash. Cloud ownership is preserved so you can restore it anytime.',
                  style: TextStyle(color: KaarbitTheme.textMuted, fontSize: 13),
                ),
                if (hasLocal) ...<Widget>[
                  const SizedBox(height: 10),
                  CheckboxListTile(
                    key: const Key('delete_local_files_checkbox'),
                    contentPadding: EdgeInsets.zero,
                    value: removeLocal,
                    onChanged: deleting
                        ? null
                        : (v) => setState(() => removeLocal = v ?? false),
                    title: const Text(
                      'Also delete local cached files to free disk space',
                      style: TextStyle(fontSize: 13),
                    ),
                  ),
                ],
                if (isCreator) ...<Widget>[
                  const SizedBox(height: 8),
                  const Text(
                    'Your original creator source folder will not be touched.',
                    style: TextStyle(
                      color: KaarbitTheme.textMuted,
                      fontSize: 12,
                    ),
                  ),
                ],
              ],
            ),
          ),
          ),
          actions: <Widget>[
            TextButton(
              onPressed: deleting ? null : () => Navigator.of(ctx).pop(),
              child: const Text('Cancel'),
            ),
            ElevatedButton(
              key: const Key('confirm_move_to_trash_btn'),
              style: ElevatedButton.styleFrom(
                backgroundColor: KaarbitTheme.dangerRed,
                foregroundColor: Colors.white,
              ),
              onPressed: deleting
                  ? null
                  : () async {
                      setState(() => deleting = true);
                      final deleteDisk = hasLocal && removeLocal;
                      final ok = await appState.deleteLibraryPack(
                        packId,
                        removeLocalFiles: deleteDisk,
                        packTitle: packTitle,
                        artist: artist,
                        isVideo: isVideo,
                        isCreator: isCreator,
                      );
                      if (ctx.mounted) {
                        Navigator.of(ctx).pop();
                      }
                      if (context.mounted) {
                        ScaffoldMessenger.of(context).showSnackBar(
                          SnackBar(
                            content: Text(
                              ok
                                  ? (deleteDisk
                                      ? 'Moved "$packTitle" to Deleted / Trash and removed local cached files.'
                                      : 'Moved "$packTitle" to Deleted / Trash.')
                                  : (appState.errorMessage ??
                                      'Could not move "$packTitle" to Trash.'),
                            ),
                          ),
                        );
                      }
                    },
              child: Text(deleting ? 'Moving...' : 'Move to Trash'),
            ),
          ],
        );
      },
    ),
  );
}
