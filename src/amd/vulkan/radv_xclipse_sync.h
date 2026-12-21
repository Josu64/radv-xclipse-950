/* SPDX-License-Identifier: MIT */
static void radv_barrier(struct radv_cmd_buffer *, uint32_t, const VkDependencyInfo *, enum rgp_barrier_reason, bool);

static void
radv_sync_r32_feedback(struct radv_cmd_buffer *cb)
{
   const VkMemoryBarrier2 memory = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
      .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
      .srcAccessMask = 0,
      .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
      .dstAccessMask = 0,
   };
   const VkDependencyInfo dep = {
      .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &memory,
   };
   for (unsigned i = 0; i < 2; ++i)
      radv_barrier(cb, 1, &dep, RGP_BARRIER_EXTERNAL_CMD_PIPELINE_BARRIER, true);

   cb->state.flush_bits |= AC_BARRIER_SYNC_AND_INV_CB | AC_BARRIER_SYNC_AND_INV_CB_META |
                           AC_BARRIER_SYNC_AND_INV_DB | AC_BARRIER_INV_L2_METADATA;
}
