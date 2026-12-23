// SPDX-License-Identifier: MIT
#pragma once
#include "radv_r32_reload.h"

/* Lives in rendering state. No command recording or image history survives end. */
struct radv_r32_writer {
   struct radv_reload_key key;
   unsigned instance;
   bool seen;
   const void *query_pool;
   unsigned query;
   bool query_closed;
};

static inline void
radv_writer_cancel(struct radv_r32_writer *w)
{
   *w = (struct radv_r32_writer){0};
}

static inline void
radv_writer_start(struct radv_r32_writer *w, struct radv_reload_key key, bool expanded, bool supported)
{
   radv_writer_cancel(w);
   if (expanded && supported)
      w->key = key;
}

/* One precise interval may cover the entire writer. Never relax the
 * inactive-query requirement at entry, take or expansion. */
static inline bool
radv_writer_query_interval(struct radv_r32_writer *w, bool begin, const void *pool, unsigned query, unsigned active,
                           bool eligible)
{
   if (!w->key.bit)
      return false;
   if (eligible && pool && !w->query_closed) {
      if (begin && !active && !w->seen && !w->query_pool) {
         w->query_pool = pool;
         w->query = query;
         return true;
      }
      if (!begin && active == 1 && w->seen && w->query_pool == pool && w->query == query) {
         w->query_closed = true;
         return true;
      }
   }
   radv_writer_cancel(w);
   return false;
}

static inline bool
radv_writer_draw_supported(const struct radv_r32_writer *w, unsigned active, bool supported)
{
   if (!supported)
      return false;
   return w->query_pool ? !w->query_closed && active == 1 : !active;
}

static inline void
radv_writer_draw(struct radv_r32_writer *w, unsigned writes, bool feedback, bool supported)
{
   if (!supported || (!w->seen && (!feedback || !(writes & w->key.bit))))
      radv_writer_cancel(w);
   else if (w->key.bit)
      w->seen = true;
}

static inline bool
radv_writer_take(struct radv_r32_writer *w, struct radv_reload_key current, bool supported)
{
   const struct radv_reload_key k = w->key;
   bool match = supported && (!w->query_pool || w->query_closed) && w->seen && k.bit && k.bit == current.bit &&
                k.image && k.image == current.image && k.view && k.view == current.view && k.bo && k.bo == current.bo &&
                k.address && k.address == current.address;
   radv_writer_cancel(w);
   return match;
}

static inline bool
radv_is_execution_barrier(const VkDependencyInfo *dep)
{
   if (dep->pNext || dep->dependencyFlags || dep->memoryBarrierCount != 1 || dep->imageMemoryBarrierCount ||
       dep->bufferMemoryBarrierCount)
      return false;
   const VkMemoryBarrier2 *m = dep->pMemoryBarriers;
   return !m->pNext && m->srcStageMask == VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT &&
          m->dstStageMask == VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT && !m->srcAccessMask && !m->dstAccessMask;
}

/* Only the internal R32 barriers may preserve a validated writer.
 * This changes bookkeeping only. Both dependencies still execute. */
static inline bool
radv_preserve_r32_writer(const struct radv_r32_writer *w, bool internal_r32_sync, bool pipeline, bool runtime,
                         bool meta, bool active, unsigned instance, unsigned count, const VkDependencyInfo *deps)
{
   return internal_r32_sync && pipeline && !runtime && !meta && active && w->seen && w->key.bit &&
          w->instance == instance && count == 1 && radv_is_execution_barrier(deps);
}
