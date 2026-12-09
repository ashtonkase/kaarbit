import 'dart:convert';
import 'dart:typed_data';

import 'package:file_picker/file_picker.dart';
import 'package:material_ui/material_ui.dart';

import '../l10n/app_localizations.dart';
import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
import '../widgets/action_modals.dart';

/// 1-to-1 mirror of `render_sales_invoices_view` in `clients/desktop/src/ui_shell.cpp`
/// plus Creator Payable summary and Payout Request form.
class PayoutsScreen extends StatefulWidget {
  const PayoutsScreen({super.key, required this.appState});

  final AppState appState;

  @override
  State<PayoutsScreen> createState() => _PayoutsScreenState();
}

class _PayoutsScreenState extends State<PayoutsScreen> {
  final _bankCodeCtrl = TextEditingController(text: '058');
  final _bankAccountCtrl = TextEditingController();
  final _amountCtrl = TextEditingController();
  bool _verifyingBank = false;
  bool _requestingPayout = false;
  String? _feedback;
  bool _feedbackIsError = false;

  @override
  void dispose() {
    _bankCodeCtrl.dispose();
    _bankAccountCtrl.dispose();
    _amountCtrl.dispose();
    super.dispose();
  }

  String _shortUuid(String id) =>
      id.length <= 10 ? id : '${id.substring(0, 8)}...';

  Future<void> _exportCsv() async {
    try {
      final csv = widget.appState.buildLedgerCsv();
      final savedUri = await FilePicker.saveFile(
        dialogTitle: 'Export Sales & Invoices CSV',
        fileName: 'kaarbit_ledger.csv',
        mimeType: 'text/csv',
        bytes: Uint8List.fromList(utf8.encode(csv)),
      );
      if (savedUri == null) return;
      final savedPath =
          savedUri.scheme == 'file' ? savedUri.toFilePath() : savedUri.toString();
      setState(() {
        _feedbackIsError = false;
        _feedback = 'Exported CSV to $savedPath';
      });
    } catch (e) {
      setState(() {
        _feedbackIsError = true;
        _feedback = e.toString();
      });
    }
  }

  Future<void> _verifyBankAccount() async {
    final code = _bankCodeCtrl.text.trim();
    final acct = _bankAccountCtrl.text.trim();
    if (code.isEmpty || acct.isEmpty) {
      setState(() {
        _feedbackIsError = true;
        _feedback = 'Enter both a bank code and NUBAN account number.';
      });
      return;
    }
    setState(() {
      _verifyingBank = true;
      _feedback = null;
    });
    try {
      final saved = await widget.appState.verifyBankAccount(
        bankCode: code,
        accountNumber: acct,
      );
      if (!mounted) return;
      setState(() {
        _feedbackIsError = false;
        _feedback =
            'Bank account verified: ${saved.accountName} (${saved.recipientCode}).';
      });
    } catch (e) {
      if (!mounted) return;
      setState(() {
        _feedbackIsError = true;
        _feedback = e.toString();
      });
    } finally {
      if (mounted) {
        setState(() => _verifyingBank = false);
      }
    }
  }

  Future<void> _submitPayoutRequest() async {
    final payableCents = widget.appState.walletBalance?.sellerPayableCents ?? 0;
    final reqUsd = double.tryParse(_amountCtrl.text.trim()) ?? 0.0;
    final reqCents = (reqUsd * 100.0).round();
    if (!widget.appState.bankAccount.isVerified) {
      setState(() {
        _feedbackIsError = true;
        _feedback = 'Verify your bank account before requesting an autonomous payout.';
      });
      return;
    }
    if (payableCents <= 0) {
      setState(() {
        _feedbackIsError = true;
        _feedback = 'No Creator Payable balance available to withdraw yet.';
      });
      return;
    }
    if (reqCents <= 0 || reqCents > payableCents) {
      setState(() {
        _feedbackIsError = true;
        _feedback =
            'Enter a payout amount between \$0.01 and ${KaarbitTheme.formatUsdCents(payableCents)}.';
      });
      return;
    }
    setState(() {
      _requestingPayout = true;
      _feedback = null;
    });
    try {
      final rec = await widget.appState.requestAutonomousPayout(
        amountCents: reqCents,
      );
      if (!mounted) return;
      setState(() {
        _feedbackIsError = false;
        _feedback =
            'Autonomous payout queued (${rec.reference}) for ${KaarbitTheme.formatUsdCents(reqCents)}.';
      });
    } catch (e) {
      if (!mounted) return;
      setState(() {
        _feedbackIsError = true;
        _feedback = e.toString();
      });
    } finally {
      if (mounted) {
        setState(() => _requestingPayout = false);
      }
    }
  }

  @override
  Widget build(BuildContext context) {
    final state = widget.appState;
    final l10n = AppLocalizations.of(context);
    final sales = state.sellerSales;
    final invoices = state.buyerInvoices;
    final bank = state.bankAccount;
    final payouts = state.autonomousPayouts;
    final payableCents = state.walletBalance?.sellerPayableCents ??
        sales.totalSellerPayableCents;

    return ListView(
      padding: const EdgeInsets.all(16),
      children: <Widget>[
        // Header Summary Card
        Container(
          padding: const EdgeInsets.all(14),
          decoration: BoxDecoration(
            color: KaarbitTheme.surface,
            borderRadius: BorderRadius.circular(14),
            border: Border.all(color: KaarbitTheme.border),
          ),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: <Widget>[
              Wrap(
                spacing: 12,
                runSpacing: 10,
                alignment: WrapAlignment.spaceBetween,
                crossAxisAlignment: WrapCrossAlignment.center,
                children: <Widget>[
                  Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: <Widget>[
                      const Text(
                        'Sales & Invoices Ledger',
                        style: TextStyle(
                          fontSize: 18,
                          fontWeight: FontWeight.w800,
                        ),
                      ),
                      const SizedBox(height: 4),
                      Text(
                        'Seller Gross: ${KaarbitTheme.formatUsdCents(sales.totalGrossCents)} '
                        '(Payable 85%: ${KaarbitTheme.formatUsdCents(payableCents)})  |  '
                        'Buyer Spent: ${KaarbitTheme.formatUsdCents(invoices.totalSpentCents)}',
                        style: const TextStyle(
                          color: KaarbitTheme.textMuted,
                          fontSize: 12,
                        ),
                      ),
                    ],
                  ),
                  Wrap(
                    spacing: 8,
                    runSpacing: 8,
                    children: <Widget>[
                      OutlinedButton.icon(
                        onPressed: () async {
                          await state.refreshSalesAndInvoices();
                          await state.refreshAccount();
                          if (mounted) {
                            setState(() {
                              _feedbackIsError = false;
                              _feedback = 'Sales & invoices refreshed.';
                            });
                          }
                        },
                        icon: const Icon(Icons.refresh_rounded, size: 16),
                        label: const Text('Refresh'),
                      ),
                      ElevatedButton.icon(
                        onPressed: _exportCsv,
                        icon: const Icon(Icons.download_rounded, size: 16),
                        label: const Text('Export CSV'),
                      ),
                    ],
                  ),
                ],
              ),
              if (_feedback != null) ...<Widget>[
                const SizedBox(height: 8),
                Text(
                  _feedback!,
                  style: TextStyle(
                    color: _feedbackIsError
                        ? KaarbitTheme.dangerRed
                        : KaarbitTheme.ownedGreen,
                    fontSize: 12,
                  ),
                ),
              ],
            ],
          ),
        ),
        const SizedBox(height: 14),

        // Autonomous Bank Account Verification & Payout Request Panel
        Container(
          padding: const EdgeInsets.all(14),
          decoration: BoxDecoration(
            color: KaarbitTheme.surface,
            borderRadius: BorderRadius.circular(14),
            border: Border.all(color: KaarbitTheme.border),
          ),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: <Widget>[
              Wrap(
                spacing: 10,
                runSpacing: 8,
                alignment: WrapAlignment.spaceBetween,
                crossAxisAlignment: WrapCrossAlignment.center,
                children: <Widget>[
                  Wrap(
                    spacing: 10,
                    runSpacing: 6,
                    crossAxisAlignment: WrapCrossAlignment.center,
                    children: <Widget>[
                      const Text(
                        'Autonomous Paystack Payouts',
                        style: TextStyle(
                          fontSize: 15,
                          fontWeight: FontWeight.w800,
                        ),
                      ),
                      Container(
                        key: const Key('payout_bank_status_badge'),
                        padding: const EdgeInsets.symmetric(
                          horizontal: 8,
                          vertical: 3,
                        ),
                        decoration: BoxDecoration(
                          color: bank.isVerified
                              ? KaarbitTheme.ownedGreen.withValues(alpha: 0.16)
                              : (bank.needsUpdate
                                  ? KaarbitTheme.dangerRed.withValues(alpha: 0.18)
                                  : KaarbitTheme.card),
                          borderRadius: BorderRadius.circular(999),
                          border: Border.all(
                            color: bank.isVerified
                                ? KaarbitTheme.ownedGreen
                                : (bank.needsUpdate
                                    ? KaarbitTheme.dangerRed
                                    : KaarbitTheme.border),
                          ),
                        ),
                        child: Text(
                          bank.isVerified
                              ? l10n.payoutBankStatusVerified
                              : (bank.needsUpdate
                                  ? l10n.payoutBankStatusNeedsUpdate
                                  : 'UNCONFIGURED'),
                          style: TextStyle(
                            color: bank.isVerified
                                ? KaarbitTheme.ownedGreen
                                : (bank.needsUpdate
                                    ? KaarbitTheme.dangerRed
                                    : KaarbitTheme.textMuted),
                            fontSize: 10.5,
                            fontWeight: FontWeight.w800,
                          ),
                        ),
                      ),
                    ],
                  ),
                  Text(
                    'Payable: ${KaarbitTheme.formatUsdCents(payableCents)}'
                    '${state.payoutHoldCents > 0 ? '  •  Hold: ${KaarbitTheme.formatUsdCents(state.payoutHoldCents)}' : ''}',
                    style: const TextStyle(
                      color: KaarbitTheme.ownedGreen,
                      fontSize: 15,
                      fontWeight: FontWeight.w800,
                    ),
                  ),
                ],
              ),
              if (bank.accountName.isNotEmpty || bank.recipientCode.isNotEmpty) ...<Widget>[
                const SizedBox(height: 6),
                Text(
                  '${bank.accountName} • ${bank.accountNumber} (${bank.recipientCode})',
                  style: const TextStyle(
                    color: KaarbitTheme.textMuted,
                    fontSize: 12,
                  ),
                ),
              ],
              const SizedBox(height: 12),
              Wrap(
                spacing: 10,
                runSpacing: 10,
                crossAxisAlignment: WrapCrossAlignment.center,
                children: <Widget>[
                  SizedBox(
                    width: 110,
                    child: TextField(
                      key: const Key('payout_bank_code_field'),
                      controller: _bankCodeCtrl,
                      decoration: const InputDecoration(
                        labelText: 'Bank Code',
                        hintText: '058',
                      ),
                    ),
                  ),
                  SizedBox(
                    width: 190,
                    child: TextField(
                      key: const Key('payout_account_number_field'),
                      controller: _bankAccountCtrl,
                      decoration: const InputDecoration(
                        labelText: 'NUBAN Account #',
                        hintText: '0123456789',
                      ),
                    ),
                  ),
                  OutlinedButton(
                    key: const Key('payout_verify_bank_btn'),
                    onPressed: _verifyingBank ? null : _verifyBankAccount,
                    child: Text(l10n.payoutVerifyBankBtn),
                  ),
                  SizedBox(
                    width: 140,
                    child: TextField(
                      key: const Key('payout_amount_field'),
                      controller: _amountCtrl,
                      keyboardType:
                          const TextInputType.numberWithOptions(decimal: true),
                      decoration: const InputDecoration(
                        labelText: 'Amount (USD)',
                        prefixText: '\$',
                      ),
                    ),
                  ),
                  ElevatedButton(
                    key: const Key('payout_request_btn'),
                    onPressed: _requestingPayout ? null : _submitPayoutRequest,
                    child: Text(l10n.payoutRequestBtn),
                  ),
                ],
              ),
              if (payouts.isNotEmpty) ...<Widget>[
                const Divider(height: 22),
                Text(
                  'AUTONOMOUS PAYOUT QUEUE & HISTORY (${payouts.length})',
                  style: const TextStyle(
                    color: KaarbitTheme.textPrimary,
                    fontSize: 11.5,
                    fontWeight: FontWeight.w800,
                  ),
                ),
                const SizedBox(height: 8),
                SingleChildScrollView(
                  scrollDirection: Axis.horizontal,
                  child: DataTable(
                    headingRowHeight: 34,
                    dataRowMinHeight: 38,
                    dataRowMaxHeight: 44,
                    columns: const <DataColumn>[
                      DataColumn(label: Text('Status')),
                      DataColumn(label: Text('Reference')),
                      DataColumn(label: Text('Amount')),
                      DataColumn(label: Text('Attempts')),
                      DataColumn(label: Text('Details')),
                    ],
                    rows: payouts.map((p) {
                      final Color stColor = switch (p.status) {
                        'PAID' => KaarbitTheme.ownedGreen,
                        'FAILED' || 'REVERSED' => KaarbitTheme.dangerRed,
                        'PENDING' || 'SUBMITTING' => KaarbitTheme.warningAmber,
                        _ => KaarbitTheme.textPrimary,
                      };
                      return DataRow(
                        cells: <DataCell>[
                          DataCell(
                            Text(
                              p.status,
                              style: TextStyle(
                                color: stColor,
                                fontWeight: FontWeight.w800,
                                fontSize: 11.5,
                              ),
                            ),
                          ),
                          DataCell(Text(p.reference)),
                          DataCell(
                            Text(KaarbitTheme.formatUsdCents(p.amountCents)),
                          ),
                          DataCell(Text('${p.attempts}')),
                          DataCell(
                            Text(
                              p.failureReason.isNotEmpty
                                  ? p.failureReason
                                  : p.updatedAtUtc,
                            ),
                          ),
                        ],
                      );
                    }).toList(growable: false),
                  ),
                ),
              ],
            ],
          ),
        ),
        const SizedBox(height: 14),

        // Seller Sales Table
        Container(
          padding: const EdgeInsets.all(14),
          decoration: BoxDecoration(
            color: KaarbitTheme.surface,
            borderRadius: BorderRadius.circular(14),
            border: Border.all(color: KaarbitTheme.border),
          ),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: <Widget>[
              Text(
                'SELLER SALES & RE-DOWNLOAD FEES (${sales.sales.length})',
                style: const TextStyle(
                  color: KaarbitTheme.ownedGreen,
                  fontSize: 12,
                  fontWeight: FontWeight.w800,
                ),
              ),
              const Divider(height: 16),
              if (sales.sales.isEmpty)
                const Padding(
                  padding: EdgeInsets.symmetric(vertical: 20),
                  child: Text(
                    'No sales recorded for this User ID yet.',
                    style: TextStyle(color: KaarbitTheme.textMuted),
                  ),
                )
              else
                SingleChildScrollView(
                  scrollDirection: Axis.horizontal,
                  child: DataTable(
                    headingRowHeight: 36,
                    dataRowMinHeight: 40,
                    dataRowMaxHeight: 44,
                    columns: const <DataColumn>[
                      DataColumn(label: Text('Date (UTC)')),
                      DataColumn(label: Text('Type')),
                      DataColumn(label: Text('Pack')),
                      DataColumn(label: Text('Buyer')),
                      DataColumn(label: Text('Gross')),
                      DataColumn(label: Text('Payable 85%')),
                      DataColumn(label: Text('Fee 15%')),
                      DataColumn(label: Text('DL #')),
                    ],
                    rows: sales.sales.map((s) {
                      return DataRow(
                        cells: <DataCell>[
                          DataCell(Text(s.createdAtUtc)),
                          DataCell(
                            Text(
                              s.eventType,
                              style: TextStyle(
                                color: s.eventType == 'REDOWNLOAD_FEE'
                                    ? KaarbitTheme.warningAmber
                                    : KaarbitTheme.ownedGreen,
                                fontWeight: FontWeight.w600,
                              ),
                            ),
                          ),
                          DataCell(
                            Text(
                              s.packTitle.isNotEmpty
                                  ? s.packTitle
                                  : _shortUuid(s.packId),
                            ),
                          ),
                          DataCell(Text(_shortUuid(s.buyerId))),
                          DataCell(
                            Text(KaarbitTheme.formatUsdCents(s.grossAmountCents)),
                          ),
                          DataCell(
                            Text(
                              KaarbitTheme.formatUsdCents(s.sellerPayableCents),
                              style: const TextStyle(
                                color: KaarbitTheme.ownedGreen,
                                fontWeight: FontWeight.w700,
                              ),
                            ),
                          ),
                          DataCell(
                            Text(KaarbitTheme.formatUsdCents(s.platformFeeCents)),
                          ),
                          DataCell(Text('${s.downloadCount}')),
                        ],
                      );
                    }).toList(growable: false),
                  ),
                ),
            ],
          ),
        ),
        const SizedBox(height: 14),

        // Buyer Invoices Table
        Container(
          padding: const EdgeInsets.all(14),
          decoration: BoxDecoration(
            color: KaarbitTheme.surface,
            borderRadius: BorderRadius.circular(14),
            border: Border.all(color: KaarbitTheme.border),
          ),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: <Widget>[
              Text(
                'BUYER PURCHASE & RE-DOWNLOAD INVOICES (${invoices.invoices.length})',
                style: const TextStyle(
                  color: KaarbitTheme.accentHover,
                  fontSize: 12,
                  fontWeight: FontWeight.w800,
                ),
              ),
              const Divider(height: 16),
              if (invoices.invoices.isEmpty)
                const Padding(
                  padding: EdgeInsets.symmetric(vertical: 20),
                  child: Text(
                    'No purchases recorded for this User ID yet.',
                    style: TextStyle(color: KaarbitTheme.textMuted),
                  ),
                )
              else
                SingleChildScrollView(
                  scrollDirection: Axis.horizontal,
                  child: DataTable(
                    headingRowHeight: 36,
                    dataRowMinHeight: 42,
                    dataRowMaxHeight: 48,
                    columns: const <DataColumn>[
                      DataColumn(label: Text('Date (UTC)')),
                      DataColumn(label: Text('Type')),
                      DataColumn(label: Text('Pack')),
                      DataColumn(label: Text('Seller')),
                      DataColumn(label: Text('Amount')),
                      DataColumn(label: Text('DLs')),
                      DataColumn(label: Text('Free Left')),
                      DataColumn(label: Text('Action')),
                    ],
                    rows: invoices.invoices.map((inv) {
                      final packLabel = inv.packTitle.isNotEmpty
                          ? inv.packTitle
                          : _shortUuid(inv.packId);
                      return DataRow(
                        cells: <DataCell>[
                          DataCell(Text(inv.createdAtUtc)),
                          DataCell(Text(inv.eventType)),
                          DataCell(Text(packLabel)),
                          DataCell(Text(_shortUuid(inv.sellerId))),
                          DataCell(
                            Text(KaarbitTheme.formatUsdCents(inv.amountCents)),
                          ),
                          DataCell(Text('${inv.downloadCount}')),
                          DataCell(Text('${inv.remainingFreeDownloads}')),
                          DataCell(
                            inv.eventType == 'PACK_PURCHASE'
                                ? Row(
                                    mainAxisSize: MainAxisSize.min,
                                    children: <Widget>[
                                      OutlinedButton(
                                        onPressed: () async {
                                          try {
                                            await state.redownloadPack(inv.packId);
                                            if (mounted) {
                                              setState(() {
                                                _feedbackIsError = false;
                                                _feedback =
                                                    'Authorized re-download for $packLabel.';
                                              });
                                            }
                                          } catch (e) {
                                            if (mounted) {
                                              setState(() {
                                                _feedbackIsError = true;
                                                _feedback = e.toString();
                                              });
                                            }
                                          }
                                        },
                                        style: OutlinedButton.styleFrom(
                                          padding: const EdgeInsets.symmetric(
                                            horizontal: 8,
                                          ),
                                          minimumSize: const Size(0, 28),
                                        ),
                                        child: Text(
                                          inv.remainingFreeDownloads > 0
                                              ? 'Re-dl (Free)'
                                              : 'Re-dl (10%)',
                                          style: const TextStyle(fontSize: 11),
                                        ),
                                      ),
                                      const SizedBox(width: 6),
                                      OutlinedButton(
                                        onPressed: () => showRateSellerModal(
                                          context: context,
                                          appState: state,
                                          receiptId: inv.receiptId,
                                          packTitle: packLabel,
                                        ),
                                        style: OutlinedButton.styleFrom(
                                          padding: const EdgeInsets.symmetric(
                                            horizontal: 8,
                                          ),
                                          minimumSize: const Size(0, 28),
                                        ),
                                        child: const Text(
                                          'Rate',
                                          style: TextStyle(fontSize: 11),
                                        ),
                                      ),
                                      const SizedBox(width: 6),
                                      OutlinedButton(
                                        onPressed: () => showReportAbuseModal(
                                          context: context,
                                          appState: state,
                                          targetUserId: inv.sellerId,
                                          packId: inv.packId,
                                          receiptId: inv.receiptId,
                                          packTitle: packLabel,
                                        ),
                                        style: OutlinedButton.styleFrom(
                                          padding: const EdgeInsets.symmetric(
                                            horizontal: 8,
                                          ),
                                          minimumSize: const Size(0, 28),
                                        ),
                                        child: const Text(
                                          'Report',
                                          style: TextStyle(fontSize: 11),
                                        ),
                                      ),
                                    ],
                                  )
                                : const Text(
                                    '-',
                                    style: TextStyle(
                                      color: KaarbitTheme.textMuted,
                                    ),
                                  ),
                          ),
                        ],
                      );
                    }).toList(growable: false),
                  ),
                ),
            ],
          ),
        ),
      ],
    );
  }
}
