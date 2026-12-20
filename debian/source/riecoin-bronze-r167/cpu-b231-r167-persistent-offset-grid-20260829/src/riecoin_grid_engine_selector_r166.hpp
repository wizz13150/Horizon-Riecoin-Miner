#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>

#include "riecoin_offset_job_grid_r164_adapter.hpp"

#ifndef RIECOIN_ENABLE_EXPERIMENTAL_R166_QUOTIENT_GRID
#define RIECOIN_ENABLE_EXPERIMENTAL_R166_QUOTIENT_GRID 0
#endif

#if RIECOIN_ENABLE_EXPERIMENTAL_R166_QUOTIENT_GRID
#include "riecoin_quotient_offset_job_grid_r166_adapter.hpp"
#endif

namespace riecoin_grid_engine_selector_r166 {

namespace r164_adapter = riecoin_offset_job_grid_r164_adapter;

using BatchOutput = r164_adapter::BatchOutput;
using WorkView = r164_adapter::WorkView;

struct SelectionReceipt {
  bool quotient_grid_compiled =
      RIECOIN_ENABLE_EXPERIMENTAL_R166_QUOTIENT_GRID != 0;
  bool quotient_grid_requested = false;
  bool quotient_grid_used = false;
  bool r164_fallback_used = false;
  std::uint64_t anchor_base_reductions_avoided = 0U;
  std::uint64_t quotient_reductions = 0U;
  std::uint64_t anchor_base_input_words_avoided = 0U;
  std::uint64_t quotient_input_words = 0U;
  std::uint64_t schedule_quotient_words = 0U;
  std::uint64_t schedule_anchor_base_words = 0U;
};

struct SelectedBatchOutput {
  BatchOutput batch{};
  SelectionReceipt selection{};
};

// This is the complete caller boundary: one compile-time gate, one explicit
// runtime request, and the unchanged R164 fallback.  With the macro at its
// default zero the R166 headers and code are absent from the engine binary.
template <typename PrimePlan, typename Dispatch, typename CancelRequested>
std::optional<SelectedBatchOutput> try_mark_complete_grid_view(
    bool runtime_enable_quotient_grid, bool use_avx512,
    const PrimePlan& plan, mpz_srcptr primorial,
    const std::array<std::uint32_t, 7>& member_offsets,
    std::span<const std::uint64_t> offsets,
    std::span<const WorkView> offset_major_work,
    std::size_t jobs_per_offset, std::size_t requested_workers,
    std::uint64_t private_bitmap_byte_cap, Dispatch&& dispatch,
    CancelRequested&& cancellation_requested,
    std::int32_t residual_abs_limit = 1 << 20,
    std::size_t cancellation_prime_interval = 4096U) {
#if RIECOIN_ENABLE_EXPERIMENTAL_R166_QUOTIENT_GRID
  if (runtime_enable_quotient_grid) {
    auto candidate =
        riecoin_quotient_offset_job_grid_r166_adapter::
            try_mark_complete_grid_view_with_r164_fallback(
                use_avx512, plan, primorial, member_offsets, offsets,
                offset_major_work, jobs_per_offset, requested_workers,
                private_bitmap_byte_cap, dispatch, cancellation_requested,
                residual_abs_limit, cancellation_prime_interval);
    if (!candidate.has_value()) return std::nullopt;
    SelectedBatchOutput selected;
    selected.batch = std::move(candidate->batch);
    selected.selection.quotient_grid_requested = true;
    selected.selection.quotient_grid_used = candidate->quotient_grid_used;
    selected.selection.r164_fallback_used = candidate->r164_fallback_used;
    selected.selection.anchor_base_reductions_avoided =
        candidate->quotient.anchor_base_reductions_avoided;
    selected.selection.quotient_reductions =
        candidate->quotient.quotient_reductions;
    selected.selection.anchor_base_input_words_avoided =
        candidate->quotient.anchor_base_input_words_avoided;
    selected.selection.quotient_input_words =
        candidate->quotient.quotient_input_words;
    selected.selection.schedule_quotient_words =
        candidate->quotient.schedule_quotient_words;
    selected.selection.schedule_anchor_base_words =
        candidate->quotient.schedule_anchor_base_words;
    return selected;
  }
#else
#endif

  auto fallback = r164_adapter::try_mark_complete_grid_view(
      use_avx512, plan, primorial, member_offsets, offsets,
      offset_major_work, jobs_per_offset, requested_workers,
      private_bitmap_byte_cap, dispatch, cancellation_requested,
      residual_abs_limit, cancellation_prime_interval);
  if (!fallback.has_value()) return std::nullopt;
  SelectedBatchOutput selected;
  selected.batch = std::move(*fallback);
  selected.selection.quotient_grid_requested =
      runtime_enable_quotient_grid;
  selected.selection.r164_fallback_used = true;
  return selected;
}

// Drop-in caller shape for the existing R164 integration.  The additional
// receipt pointer is optional; omitting it changes neither coverage nor
// publication, while a non-null pointer exposes every displaced reduction.
template <typename PrimePlan, typename Dispatch, typename CancelRequested>
std::optional<BatchOutput> try_mark_complete_grid_batch(
    bool runtime_enable_quotient_grid, bool use_avx512,
    const PrimePlan& plan, mpz_srcptr primorial,
    const std::array<std::uint32_t, 7>& member_offsets,
    std::span<const std::uint64_t> offsets,
    std::span<const WorkView> offset_major_work,
    std::size_t jobs_per_offset, std::size_t requested_workers,
    std::uint64_t private_bitmap_byte_cap, Dispatch&& dispatch,
    CancelRequested&& cancellation_requested,
    SelectionReceipt* selection_receipt = nullptr,
    std::int32_t residual_abs_limit = 1 << 20,
    std::size_t cancellation_prime_interval = 4096U) {
  auto selected = try_mark_complete_grid_view(
      runtime_enable_quotient_grid, use_avx512, plan, primorial,
      member_offsets, offsets, offset_major_work, jobs_per_offset,
      requested_workers, private_bitmap_byte_cap,
      std::forward<Dispatch>(dispatch),
      std::forward<CancelRequested>(cancellation_requested),
      residual_abs_limit, cancellation_prime_interval);
  if (!selected.has_value()) return std::nullopt;
  if (selection_receipt != nullptr)
    *selection_receipt = selected->selection;
  return std::move(selected->batch);
}

}  // namespace riecoin_grid_engine_selector_r166
