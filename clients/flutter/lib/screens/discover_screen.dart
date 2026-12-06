import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';
import 'package:url_launcher/url_launcher.dart';

import '../models/pack_item.dart';
import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
import '../widgets/pack_card.dart';

class DiscoverScreen extends StatefulWidget {
  const DiscoverScreen({super.key, required this.appState});

  final AppState appState;

  @override
  State<DiscoverScreen> createState() => _DiscoverScreenState();
}

class _DiscoverScreenState extends State<DiscoverScreen> {
  final _mobileSearchController = TextEditingController();

  @override
  void dispose() {
    _mobileSearchController.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final state = widget.appState;
    return RefreshIndicator(
      onRefresh: state.refreshDiscover,
      child: CustomScrollView(
        slivers: <Widget>[
          SliverToBoxAdapter(
            child: Padding(
              padding: const EdgeInsets.fromLTRB(16, 16, 16, 8),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: <Widget>[
                  if (MediaQuery.of(context).size.width < 900) ...<Widget>[
                    TextField(
                      controller: _mobileSearchController,
                      onSubmitted: state.setSearchQuery,
                      decoration: InputDecoration(
                        hintText: 'Search tracks, movies, creators...',
                        prefixIcon: const Icon(Icons.search_rounded, size: 18),
                        suffixIcon: _mobileSearchController.text.isNotEmpty
                            ? IconButton(
                                icon: const Icon(Icons.clear_rounded, size: 16),
                                onPressed: () {
                                  _mobileSearchController.clear();
                                  state.setSearchQuery('');
                                },
                              )
                            : null,
                      ),
                    ),
                    const SizedBox(height: 12),
                  ],
                  SingleChildScrollView(
                    scrollDirection: Axis.horizontal,
                    child: Row(
                      children: DiscoveryFilter.values.map((filter) {
                        final selected = state.activeFilter == filter;
                        return Padding(
                          padding: const EdgeInsets.only(right: 8),
                          child: ChoiceChip(
                            label: Text(filter.label),
                            selected: selected,
                            selectedColor: KaarbitTheme.accent,
                            onSelected: (_) => state.setDiscoveryFilter(filter),
                          ),
                        );
                      }).toList(growable: false),
                    ),
                  ),
                  if (state.availableTags.isNotEmpty) ...<Widget>[
                    const SizedBox(height: 10),
                    SingleChildScrollView(
                      scrollDirection: Axis.horizontal,
                      child: Row(
                        children: <Widget>[
                          if (state.selectedTags.isNotEmpty)
                            Padding(
                              padding: const EdgeInsets.only(right: 8),
                              child: ActionChip(
                                label: const Text('Clear tags'),
                                onPressed: state.clearTags,
                              ),
                            ),
                          ...state.availableTags.map((tag) {
                            final selected = state.selectedTags.contains(tag);
                            return Padding(
                              padding: const EdgeInsets.only(right: 8),
                              child: FilterChip(
                                label: Text('#$tag'),
                                selected: selected,
                                onSelected: (_) => state.toggleTag(tag),
                              ),
                            );
                          }),
                        ],
                      ),
                    ),
                  ],
                ],
              ),
            ),
          ),
          if (state.isBusy && state.discoverPacks.isEmpty)
            const SliverFillRemaining(
              child: Center(child: CircularProgressIndicator()),
            )
          else if (state.discoverPacks.isEmpty)
            SliverFillRemaining(
              hasScrollBody: false,
              child: Center(
                child: Padding(
                  padding: const EdgeInsets.all(24),
                  child: Column(
                    mainAxisSize: MainAxisSize.min,
                    children: <Widget>[
                      const Icon(
                        Icons.graphic_eq_rounded,
                        size: 48,
                        color: KaarbitTheme.textMuted,
                      ),
                      const SizedBox(height: 12),
                      Text(
                        state.errorMessage ??
                            'No packs found for this filter yet.',
                        textAlign: TextAlign.center,
                        style: const TextStyle(color: KaarbitTheme.textMuted),
                      ),
                      const SizedBox(height: 12),
                      OutlinedButton.icon(
                        onPressed: state.refreshDiscover,
                        icon: const Icon(Icons.refresh_rounded, size: 18),
                        label: const Text('Refresh'),
                      ),
                    ],
                  ),
                ),
              ),
            )
          else
            SliverPadding(
              padding: const EdgeInsets.fromLTRB(16, 8, 16, 24),
              sliver: SliverLayoutBuilder(
                builder: (context, constraints) {
                  const maxExtent = 260.0;
                  const spacing = 16.0;
                  final crossAxisCount = math.max(
                    1,
                    ((constraints.crossAxisExtent + spacing) /
                            (maxExtent + spacing))
                        .ceil(),
                  );
                  final tileWidth = (constraints.crossAxisExtent -
                          spacing * (crossAxisCount - 1)) /
                      crossAxisCount;
                  final tileHeight = tileWidth + 148;

                  return SliverGrid(
                    gridDelegate: SliverGridDelegateWithMaxCrossAxisExtent(
                      maxCrossAxisExtent: maxExtent,
                      crossAxisSpacing: spacing,
                      mainAxisSpacing: spacing,
                      mainAxisExtent: tileHeight,
                    ),
                    delegate: SliverChildBuilderDelegate(
                      (context, index) {
                        final pack = state.discoverPacks[index];
                        return PackCard(
                          pack: pack,
                          checkoutUrl: state.api.storeCheckoutUrl(pack.packId),
                          onPlayFull: () => state.playPack(pack, preview: false),
                          onPlayPreview: () =>
                              state.playPack(pack, preview: true),
                          onOpenCheckout: () =>
                              _openWebCheckout(context, state, pack),
                        );
                      },
                      childCount: state.discoverPacks.length,
                    ),
                  );
                },
              ),
            ),
        ],
      ),
    );
  }

  Future<void> _openWebCheckout(
    BuildContext context,
    AppState state,
    PackItem pack,
  ) async {
    final uri = Uri.parse(state.api.storeCheckoutUrl(pack.packId));
    final ok = await launchUrl(uri, mode: LaunchMode.externalApplication);
    if (!ok && context.mounted) {
      ScaffoldMessenger.of(context).showSnackBar(
        SnackBar(content: Text('Could not open ${uri.toString()}')),
      );
    }
  }
}
