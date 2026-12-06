import '../theme/kaarbit_theme.dart';

class WalletBalance {
  const WalletBalance({
    required this.userId,
    required this.walletBalanceCents,
    required this.sellerPayableCents,
    required this.relayEarningsCents,
  });

  final String userId;
  final int walletBalanceCents;
  final int sellerPayableCents;
  final int relayEarningsCents;

  String get formattedWalletBalance => KaarbitTheme.formatUsdCents(walletBalanceCents);
  String get formattedSellerPayable => KaarbitTheme.formatUsdCents(sellerPayableCents);
  String get formattedRelayEarnings => KaarbitTheme.formatUsdCents(relayEarningsCents);

  factory WalletBalance.fromJson(Map<String, dynamic> json) {
    return WalletBalance(
      userId: (json['user_id'] as String?) ?? '',
      walletBalanceCents: (json['wallet_balance_cents'] as num?)?.toInt() ?? 0,
      sellerPayableCents: (json['seller_payable_cents'] as num?)?.toInt() ?? 0,
      relayEarningsCents: (json['relay_earnings_cents'] as num?)?.toInt() ?? 0,
    );
  }
}
