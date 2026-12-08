class CreatorBankAccount {
  const CreatorBankAccount({
    this.id = '',
    this.creatorId = '',
    this.bankCode = '',
    this.accountNumber = '',
    this.accountName = '',
    this.recipientCode = '',
    this.status = 'UNCONFIGURED',
    this.updatedAtUtc = '',
  });

  final String id;
  final String creatorId;
  final String bankCode;
  final String accountNumber;
  final String accountName;
  final String recipientCode;
  final String status;
  final String updatedAtUtc;

  bool get isVerified => status == 'VERIFIED';
  bool get needsUpdate => status == 'NEEDS_UPDATE';

  factory CreatorBankAccount.fromJson(Map<String, dynamic> json) {
    return CreatorBankAccount(
      id: (json['id'] as String?) ?? '',
      creatorId: (json['creator_id'] as String?) ?? '',
      bankCode: (json['bank_code'] as String?) ?? '',
      accountNumber: (json['account_number'] as String?) ?? '',
      accountName: (json['account_name'] as String?) ?? '',
      recipientCode: (json['recipient_code'] as String?) ?? '',
      status: (json['status'] as String?) ?? 'UNCONFIGURED',
      updatedAtUtc: (json['updated_at_utc'] as String?) ?? '',
    );
  }
}

class AutonomousPayoutRecord {
  const AutonomousPayoutRecord({
    required this.id,
    required this.creatorId,
    required this.amountKobo,
    required this.amountCents,
    required this.currency,
    required this.reference,
    this.transferCode = '',
    required this.status,
    this.attempts = 0,
    this.fundsLocked = false,
    this.failureReason = '',
    this.createdAtUtc = '',
    this.updatedAtUtc = '',
  });

  final String id;
  final String creatorId;
  final int amountKobo;
  final int amountCents;
  final String currency;
  final String reference;
  final String transferCode;
  final String status;
  final int attempts;
  final bool fundsLocked;
  final String failureReason;
  final String createdAtUtc;
  final String updatedAtUtc;

  factory AutonomousPayoutRecord.fromJson(Map<String, dynamic> json) {
    return AutonomousPayoutRecord(
      id: (json['id'] as String?) ?? '',
      creatorId: (json['creator_id'] as String?) ?? '',
      amountKobo: (json['amount_kobo'] as num?)?.toInt() ?? 0,
      amountCents: (json['amount_cents'] as num?)?.toInt() ?? 0,
      currency: (json['currency'] as String?) ?? 'NGN',
      reference: (json['reference'] as String?) ?? '',
      transferCode: (json['transfer_code'] as String?) ?? '',
      status: (json['status'] as String?) ?? 'QUEUED',
      attempts: (json['attempts'] as num?)?.toInt() ?? 0,
      fundsLocked: json['funds_locked'] as bool? ?? false,
      failureReason: (json['failure_reason'] as String?) ?? '',
      createdAtUtc: (json['created_at_utc'] as String?) ?? '',
      updatedAtUtc: (json['updated_at_utc'] as String?) ?? '',
    );
  }
}

class PayoutsDashboardData {
  const PayoutsDashboardData({
    this.bankAccount = const CreatorBankAccount(),
    this.payableCents = 0,
    this.payoutHoldCents = 0,
    this.payouts = const <AutonomousPayoutRecord>[],
  });

  final CreatorBankAccount bankAccount;
  final int payableCents;
  final int payoutHoldCents;
  final List<AutonomousPayoutRecord> payouts;

  factory PayoutsDashboardData.fromJson(Map<String, dynamic> json) {
    final bankJson = json['bank_account'];
    final rawPayouts = json['payouts'];
    return PayoutsDashboardData(
      bankAccount: bankJson is Map<String, dynamic>
          ? CreatorBankAccount.fromJson(bankJson)
          : const CreatorBankAccount(),
      payableCents: (json['payable_cents'] as num?)?.toInt() ?? 0,
      payoutHoldCents: (json['payout_hold_cents'] as num?)?.toInt() ?? 0,
      payouts: rawPayouts is List
          ? rawPayouts
              .whereType<Map<String, dynamic>>()
              .map(AutonomousPayoutRecord.fromJson)
              .toList(growable: false)
          : const <AutonomousPayoutRecord>[],
    );
  }
}
