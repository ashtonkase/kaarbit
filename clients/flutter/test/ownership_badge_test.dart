import 'package:flutter/foundation.dart';
import 'package:material_ui/material_ui.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:kaarbit_app/models/pack_item.dart';
import 'package:kaarbit_app/theme/kaarbit_theme.dart';
import 'package:kaarbit_app/widgets/pack_card.dart';

void main() {
  Widget wrapCard(PackItem pack) {
    return MaterialApp(
      theme: KaarbitTheme.dark(),
      home: Scaffold(
        body: SizedBox(
          width: 240,
          height: 380,
          child: PackCard(
            pack: pack,
            checkoutUrl: 'https://store.kaarbit.ng/?pack=${pack.packId}',
            onPlayFull: () {},
            onPlayPreview: () {},
            onOpenCheckout: () {},
          ),
        ),
      ),
    );
  }

  testWidgets('Unowned pack shows price and hides Owned/Your Upload badges',
      (tester) async {
    const pack = PackItem(
      packId: 'p1',
      sellerId: 's1',
      title: 'Lagos Midnight',
      artist: 'Kaarbit Studio',
      mediaType: 'MUSIC',
      priceCents: 1250,
      isOwned: false,
      isCreator: false,
    );

    await tester.pumpWidget(wrapCard(pack));

    expect(find.text('\$12.50'), findsOneWidget);
    expect(find.text('Owned'), findsNothing);
    expect(find.text('Your Upload'), findsNothing);
    expect(find.text('30s'), findsOneWidget);
    // In flutter_test, defaultTargetPlatform is android -> concise 'Store' label.
    expect(find.text('Store'), findsOneWidget);
    expect(find.text('Get on Web'), findsNothing);
    expect(find.text('Buy on Web'), findsNothing);
    expect(tester.takeException(), isNull);
  });

  testWidgets('Desktop PackCard shows concise Buy button without truncation',
      (tester) async {
    debugDefaultTargetPlatformOverride = TargetPlatform.windows;
    addTearDown(() => debugDefaultTargetPlatformOverride = null);

    const pack = PackItem(
      packId: 'p1',
      sellerId: 's1',
      title: 'Lagos Midnight',
      artist: 'Kaarbit Studio',
      mediaType: 'MUSIC',
      priceCents: 1250,
      isOwned: false,
      isCreator: false,
    );

    await tester.pumpWidget(wrapCard(pack));

    expect(find.text('30s'), findsOneWidget);
    expect(find.text('Buy'), findsOneWidget);
    expect(find.text('Buy on Web'), findsNothing);
    expect(tester.takeException(), isNull);
  });

  testWidgets('Owned pack hides price and shows Owned badge + Play button',
      (tester) async {
    const pack = PackItem(
      packId: 'p2',
      sellerId: 's1',
      title: 'Abuja Echoes',
      artist: 'Kaarbit Studio',
      mediaType: 'MUSIC',
      priceCents: 1500,
      isOwned: true,
      isCreator: false,
    );

    await tester.pumpWidget(wrapCard(pack));

    expect(find.text('\$15.00'), findsNothing);
    expect(find.text('Owned'), findsOneWidget);
    expect(find.text('Play'), findsOneWidget);
  });

  testWidgets('Creator pack hides price and shows Your Upload badge + Play',
      (tester) async {
    const pack = PackItem(
      packId: 'p3',
      sellerId: 's1',
      title: 'Director Cut',
      artist: 'Kaarbit Studio',
      mediaType: 'MOVIE',
      priceCents: 2999,
      isOwned: true,
      isCreator: true,
    );

    await tester.pumpWidget(wrapCard(pack));

    expect(find.text('\$29.99'), findsNothing);
    expect(find.text('Your Upload'), findsOneWidget);
    expect(find.text('Play'), findsOneWidget);
  });
}
