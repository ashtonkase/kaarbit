import 'package:flutter_test/flutter_test.dart';
import 'package:kaarbit_app/models/network_notice.dart';
import 'package:kaarbit_app/services/notice_store.dart';
import 'package:shared_preferences/shared_preferences.dart';

void main() {
  test('NoticeStore deduplicates by ID and persists dismissed notices',
      () async {
    SharedPreferences.setMockInitialValues(<String, Object>{});
    final prefs = await SharedPreferences.getInstance();
    final store = NoticeStore(prefs);

    const incoming = <NetworkNotice>[
      NetworkNotice(
        id: 'notice-1',
        title: 'Maintenance Window',
        body: 'Control plane upgrade at 02:00 UTC.',
      ),
      NetworkNotice(
        id: 'notice-1',
        title: 'Maintenance Window Duplicate',
        body: 'Duplicate entry should be deduplicated.',
      ),
      NetworkNotice(
        id: 'notice-2',
        title: 'New Creator Tools',
        body: 'Series notifications are live.',
      ),
    ];

    final initialVisible = store.filterAndDeduplicate(incoming);
    expect(initialVisible.map((n) => n.id).toList(), <String>[
      'notice-1',
      'notice-2',
    ]);

    await store.dismissNotice('notice-1');
    final afterDismiss = store.filterAndDeduplicate(incoming);
    expect(afterDismiss.map((n) => n.id).toList(), <String>['notice-2']);

    // Simulate app restart with a fresh NoticeStore reading the same prefs.
    final reloadedStore = NoticeStore(prefs);
    final reloadedVisible = reloadedStore.filterAndDeduplicate(incoming);
    expect(reloadedVisible.map((n) => n.id).toList(), <String>['notice-2']);
  });
}
