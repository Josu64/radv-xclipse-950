// SPDX-License-Identifier: MIT
#include "../radv_writer202.h"
#include <assert.h>

int
main(void)
{
   VkMemoryBarrier2 m = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                         .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                         .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT};
   VkDependencyInfo dep = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &m};
   for (unsigned i = 0; i < 12; ++i) {
      struct radv_writer202 w = {.key.bit = i == 8 ? 0 : 8, .instance = 7, .seen = i != 9};
      dep.imageMemoryBarrierCount = i == 10;
      m.srcAccessMask = i == 11 ? VK_ACCESS_2_MEMORY_WRITE_BIT : 0;
      for (unsigned j = 0; j < 2; ++j)
         assert(radv_keep_writer205(&w, i != 1, i != 2, i == 3, i == 4, i != 5, i == 6 ? 8 : 7,
                                    i == 7 ? 2 : 1, &dep) == (i == 0));
   }
}
