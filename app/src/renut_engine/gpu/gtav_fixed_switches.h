#pragma once

#include <cstdint>

namespace banjo::renut_gpu {

#if defined(GTAV_FIXED_SWITCHES) && !defined(SSASR_NO_AB)
#error "GTAV_FIXED_SWITCHES needs SSASR_NO_AB: an A/B half changes the switches it fixes"
#endif

struct FixedSwitch {
  uint8_t id;
  bool on;
  const char *key;
};

inline constexpr FixedSwitch kFixedSwitches[] = {
    {kDsRsKeyWords, true, "deadpool_rs_key_words"},
    {kDsSparseStreams, false, "deadpool_whole_sparse_streams"},
    {kDsDropUnusedDepth, false, "deadpool_drop_unused_depth"},
    {kDsRsIdWays, true, "deadpool_rs_id_4way"},
    {kDsEdramInheritViewSync, false, "deadpool_edram_inherit_view_sync"},
    {kDsPageSerialGroups, true, "renut_page_serial_groups"},
    {kDsConstGroups, true, "renut_constants_by_group"},
    {kDsKeptTargetsUnhanded, true, "renut_kept_targets_unhanded"},
    {kDsChunkStreams, false, "renut_chunk_vertex_streams"},
    {kDsDynamicBuffers, true, "renut_whole_dynamic_buffers"},
    {kDsMeshNext, false, "renut_mesh_next_prefetch"},
    {kDsFetchNoneKept, true, "renut_fetch_none_kept"},
    {kDsSpecLinesNarrow, true, "renut_spec_lines_narrow"},
    {kDsHostPackets, false, "banjo_renut_host_packets"},
    {kDsTexSlotsKept, true, "renut_texture_slots_kept"},
    {kDsAsuraViewSync32bpp, false, "asura_renut_view_sync_32bpp"},
    {kDsClearRepeat, true, "banjo_renut_clear_repeat"},
    {kDsIbHeaderPrefetch, true, "renut_ib_header_prefetch"},
    {kDsStageSwap, true, "banjo_deko3d_stage_swap"},
    {kDsSasrtExpShadowNofill, false, "sasrt_gpu_exp_shadow_nofill"},
    {kDsFetchUploadMemo, true, "renut_fetch_upload_memo"},
    {kDsRangeProofMemo, true, "renut_range_proof_memo"},
    {kDsMeshBindWords, true, "renut_mesh_bind_words"},
    {kDsChunkWordsNeon, true, "renut_chunk_words_neon"},
    {kDsChainWordFields, true, "renut_chain_word_fields"},
    {kDsGiveReadonly, true, "renut_capture_give_readonly"},
    {kDsChainResume, false, "renut_chain_resume"},
    {kDsAllSurfaceHeaders, false, "banjo_renut_all_surface_headers"},
    {kDsIlomiloClipDisable, false, "ilomilo_renut_clip_disable"},
    {kDsClamp7e3, true, "dishonored_renut_clamp_7e3"},
    {kDsAsuraShadowDirtyRectOn, false, "asura_shadow_dirty_rect"},
    {kDsChainReuseOn, true, "banjo_renut_chain_reuse"},
    {kDsSasrtExpNoExports, false, "sasrt_gpu_exp_no_exports"},
    {kDsSecondSightingOn, true, "banjo_renut_stream_second_sighting"},
    {kDsChangingFirstOn, true, "renut_range_changing_first"},
    {kDsDmcColorHandOverReadonlyOn, true, "dmc_renut_color_handover_readonly"},
    {kDsClipPlaneKeptOn, true, "renut_clip_plane_kept"},
    {kDsPointFastStateOn, true, "banjo_renut_point_fast_state"},
    {kDsPointFastDrawOn, true, "banjo_renut_point_fast_draw"},
    {kDsFetch3DKeptOn, true, "renut_fetch3d_mask_kept"},
    {kDsFetchFiltersOn, false, "banjo_renut_fetch_filters"},
    {kDsQuadIndicesOn, true, "banjo_renut_quad_indices"},
    {kDsWholeNoOverlapOn, true, "sasrt_whole_no_overlap"},
    {kDsWrittenBackoffOn, true, "renut_whole_written_backoff"},
    {kDsFetchSameKeptOn, true, "renut_fetch_same_kept"},
    {kDsAsuraSpecWrittenTargetsOn, true, "asura_renut_spec_written_targets"},
    {kDsSpecKeepsOn, false, "renut_spec_keeps"},
    {kDsSpecBoundOnlyOn, true, "renut_spec_bound_only"},
    {kDsTexSlotChunksOn, true, "renut_texture_slot_chunks"},
    {kDsFastTargetWordsOn, true, "renut_fast_target_words"},
    {kDsKeySpecKeptOn, true, "renut_key_spec_kept"},
    {kDsLiteralGroupsKeptOn, true, "renut_literal_groups_kept"},
    {kDsConstEmptyExitOn, true, "renut_const_push_empty_exit"},
    {kDsConstSkipCompareOn, true, "renut_push_constants_skip_compare"},
    {kDsMeshTwoWayOn, true, "renut_mesh_objects_2way"},
    {kDsMeshReproveByObjectOn, true, "renut_mesh_reprove_by_object"},
    {kDsMeshReprovePrefetchOn, true, "renut_mesh_reprove_prefetch"},
    {kDsFillFirstPassSkipOn, true, "renut_fill_first_pass_skip"},
    {kDsStreamSourceMemoOn, true, "renut_stream_source_memo"},
    {kDsRangeSourceMemoOn, true, "renut_range_source_memo"},
    {kDsBoundFetchEndianOn, true, "pgr3_bound_fetch_endian"},
    {kDsFetchFamilyOn, true, "renut_fetch_pool_family"},
    {kDsTextureEpochPrefetchOn, false, "renut_texture_epoch_prefetch"},
    {kDsTextureMemo8kOn, true, "renut_texture_memo_8k"},
    {kDsFetchByBaseOn, false, "renut_fetch_by_base"},
    {kDsFetchContainedFirstOn, true, "renut_fetch_contained_first"},
    {kDsFetchCacheSmallOnlyOn, false, "renut_fetch_cache_small_only"},
    {kDsTextureSlotSkipOn, false, "banjo_renut_texture_slot_skip"},
    {kDsSsasrFetchConvHiOn, true, "ssasr_gpu_fetch_conversion_hi"},
    {kDsSsasrScaleSpecOn, false, "ssasr_gpu_fetch_scale_spec"},
    {kDsSsasrSizeRoundTripOn, true, "ssasr_gpu_size_roundtrip"},
    {kDsAsuraFixed16BiasOn, false, "asura_renut_fixed16_bias"},
    {kDsWgtWholeBuffers, true, "banjo_renut_whole_buffers"},
    {kDsFtDefaultsCopy, true, "banjo_renut_texture_defaults_copy"},
    {kDsPfcLiteralsResident, true, "banjo_renut_literals_resident"},
    {kDsBsStreamMask, true, "banjo_renut_stream_mask"},
    {kDsUvfFetchLead, true, "renut_fetch_lead_bytes"},
    {kDsSampleMask, false, "banjo_deko3d_sample_mask"},
    {kDsSmallKeeps, true, "renut_draw_small_keeps"},
    {kDsSpecHeld, true, "renut_spec_held"},
    {kDsStepMemo, false, "renut_step_inputs_kept"},
    {kDsMemoBindGen, false, "renut_memo_bind_gen"},
    {kDsSpecTable, true, "renut_spec_table"},
    {kDsSpecStamp, true, "renut_spec_stamps"},
    {kDsKeySpecByKeep, true, "renut_key_spec_by_keep"},
    {kDsMemoMatchFirst, true, "renut_memo_match_first"},
    {kDsLoopConstantsOn, true, "halo3_renut_loop_constants"},
    {kDsPageSerialSupers, true, "renut_page_serial_supers"},
    {kDsMemoSetSecondLines, false, "renut_memo_set_second_lines"},
    {kDsChunkFieldOne, true, "renut_chunk_field_one"},
    {kDsUserClipPlane, true, "rr6_user_clip_plane"},
    {kDsClipPlaneSkip, true, "deadpool_clip_plane_skip"},
    {kDsRound3Keeps, true, "renut_draw_round3_keeps"},
    {kDsFastPrefetchesLate, true, "renut_fast_prefetches_late"},
    {kDsMeshPrefetchHitLines, false, "renut_mesh_prefetch_hit_lines"},
    {kDsTargetWritesPrefetchOff, true, "renut_target_writes_prefetch_off"},
    {kDsKeptHeadersPrefetch, false, "renut_kept_headers_prefetch"},
    {kDsTextureMemo16k, true, "renut_texture_memo_16k"},
    {kDsMeshObjects16k, true, "renut_mesh_objects_16k"},
    {kDsChainFieldsSkip, true, "renut_chain_fields_skip"},
    {kDsRecordOpsInline, true, "renut_record_ops_inline"},
    {kDsZeroStreamOnce, true, "renut_zero_stream_once"},
};

struct FixedSwitchTable {
  uint8_t v[256] = {};
};
constexpr FixedSwitchTable MakeFixedSwitchTable() {
  FixedSwitchTable t;
#if defined(GTAV_FIXED_SWITCHES)
  for (const FixedSwitch &s : kFixedSwitches)
    t.v[s.id] = s.on ? 2 : 1;
#endif
  return t;
}
inline constexpr FixedSwitchTable kFixedSwitchTable = MakeFixedSwitchTable();

}  // namespace banjo::renut_gpu
