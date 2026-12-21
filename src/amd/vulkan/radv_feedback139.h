/* R32 feedback tracking. One history per rendering, one bit per
 * color attachment. A Vulkan view fixes the image, mip and layer range. */
#ifndef RADV_FEEDBACK139_H
#define RADV_FEEDBACK139_H

struct radv_history139 {
   const void *views[8];
   unsigned dcc, written;
};

static inline void
radv_139_bind(struct radv_history139 *h, unsigned slot, const void *view, bool compressed)
{
   unsigned bit = 1u << slot;
   if (view != h->views[slot] || !compressed)
      h->written &= ~bit;
   h->views[slot] = view;
   h->dcc = (h->dcc & ~bit) | (compressed ? bit : 0);
}

struct radv_choice139 {
   unsigned eligible, prior, writes, hits;
};

static inline struct radv_choice139
radv_139_step(struct radv_history139 *h, unsigned bound, unsigned mask, unsigned enable, unsigned shader,
              bool discard, bool feedback)
{
   struct radv_choice139 c = {.eligible = bound & h->dcc};
   c.prior = h->written & c.eligible;
   if (!discard) {
      const unsigned red = mask & enable & shader;
      for (unsigned i = 0; i < 8; ++i)
         if (red & (1u << (4 * i)))
            c.writes |= c.eligible & (1u << i);
   }
   c.hits = feedback ? c.prior & c.writes : 0;
   /* A write without feedback still matters to the next consumer. */
   h->written = c.prior | c.writes;
   return c;
}

static inline bool
radv_139_auto(unsigned policy)
{
   return policy == 'A' || policy == 'B';
}

#endif
