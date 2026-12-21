// SPDX-License-Identifier: MIT
#include "../radv_writer202.h"
#include <assert.h>

int
main(void)
{
   int image, view, bo;
   const struct radv_reload_key k = {&image, &view, &bo, 4096, 8};
   for (unsigned i = 0; i < 15; i++) {
      struct radv_writer202 w;
      struct radv_reload_key end = k;
      radv_writer_start(&w, k, i != 1, i != 2);
      if (i != 3) {
         radv_writer_draw(&w, i == 4 ? 1 : 8, i != 5, i != 6);
         radv_writer_draw(&w, 8, true, i != 7);
      }
      if (i == 8) radv_writer_cancel(&w);
      if (i == 9) end.image = &view;
      if (i == 10) end.view = &image;
      if (i == 11) end.bo = &image;
      if (i == 12) end.address++;
      if (i == 13) end.bit = 1;
      assert(radv_writer_take(&w, end, i != 14) == (i == 0));
      assert(!radv_writer_take(&w, k, true));
   }
}
