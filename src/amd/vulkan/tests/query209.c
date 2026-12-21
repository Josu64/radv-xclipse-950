// SPDX-License-Identifier: MIT
#include "../radv_writer202.h"
#include <assert.h>

int
main(void)
{
   int image, view, bo, pool, other;
   const struct radv_reload_key key = {&image, &view, &bo, 4096, 8};
   for (unsigned i = 0; i < 17; i++) {
      struct radv_writer202 w;
      radv_writer_start(&w, key, true, true);
      if (i == 1) radv_writer_draw(&w, 8, true, true);
      radv_writer_interval209(&w, true, &pool, 7, i == 2, i != 3);
      if (i == 4) radv_writer_interval209(&w, true, &other, 0, 1, true);
      if (i != 5)
         radv_writer_draw(&w, 8, true, radv_writer_draw209(&w, i == 6 ? 2 : 1, i == 7 ? 6 : 2));
      if (i != 8)
         radv_writer_interval209(&w, false, i == 9 ? &other : &pool, i == 10 ? 8 : 7, i == 11 ? 0 : 1, i != 12);
      if (i == 13) radv_writer_draw(&w, 8, true, radv_writer_draw209(&w, 0, 0));
      if (i == 14) radv_writer_interval209(&w, true, &pool, 8, 0, true);
      if (i == 15) radv_writer_interval209(&w, false, &pool, 7, 1, true);
      assert(radv_writer_take(&w, key, i != 16) == (i == 0));
      assert(!w.query_pool && !w.query_closed && !w.key.bit);
   }
}
