// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>

/* R32 feedback tracking. One history per rendering, one bit per
 * color attachment. A Vulkan view fixes the image, mip and layer range. */
struct radv_r32_history {
   const void *views[8];
   unsigned dcc, written;
};

static inline void
radv_r32_bind(struct radv_r32_history *h, unsigned slot, const void *view, bool compressed)
{
   unsigned bit = 1u << slot;
   if (view != h->views[slot] || !compressed)
      h->written &= ~bit;
   h->views[slot] = view;
   h->dcc = (h->dcc & ~bit) | (compressed ? bit : 0);
}

struct radv_r32_draw {
   unsigned writes, hits;
};

static inline struct radv_r32_draw
radv_r32_record_draw(struct radv_r32_history *h, unsigned bound, unsigned mask, unsigned enable, unsigned shader,
                     bool discard, bool feedback)
{
   const unsigned eligible = bound & h->dcc;
   const unsigned prior = h->written & eligible;
   struct radv_r32_draw draw = {0};
   if (!discard) {
      const unsigned red = mask & enable & shader;
      for (unsigned i = 0; i < 8; ++i)
         if (red & (1u << (4 * i)))
            draw.writes |= eligible & (1u << i);
   }
   draw.hits = feedback ? prior & draw.writes : 0;
   /* A write without feedback still matters to the next consumer. */
   h->written = prior | draw.writes;
   return draw;
}
