/*
 * SPDX-License-Identifier: MIT
 */

#include "amdgfxregs.h"
#include "nir_builder.h"
#include "radv_nir.h"

static nir_def *
field(nir_builder *b, nir_def *word, uint32_t mask)
{
   return nir_ubfe_imm(b, word, ffs(mask) - 1, util_bitcount(mask));
}

static nir_def *
supported_address(nir_builder *b, nir_def *address)
{
   return nir_ior(b, nir_ieq_imm(b, address, V_008F30_SQ_TEX_WRAP),
                  nir_ior(b, nir_ieq_imm(b, address, V_008F30_SQ_TEX_CLAMP_LAST_TEXEL),
                          nir_ieq_imm(b, address, V_008F30_SQ_TEX_CLAMP_BORDER)));
}

static nir_def *
interpolate(nir_builder *b, nir_def *a, nir_def *c, nir_def *weight)
{
   return nir_ffma(b, weight, nir_fsub(b, c, a), a);
}

static nir_def *
read_level(nir_builder *b, nir_texop op, nir_def *image, nir_def *sampler, nir_def *coord, nir_def *lod)
{
   nir_tex_instr *read = nir_tex_instr_create(b->shader, 4);
   read->op = op;
   read->sampler_dim = GLSL_SAMPLER_DIM_2D;
   read->is_array = coord->num_components == 3;
   read->coord_components = coord->num_components;
   read->dest_type = nir_type_float32;
   read->src[0] = nir_tex_src_for_ssa(nir_tex_src_texture_handle, image);
   read->src[1] = nir_tex_src_for_ssa(nir_tex_src_sampler_handle, sampler);
   read->src[2] = nir_tex_src_for_ssa(nir_tex_src_coord, coord);
   read->src[3] = nir_tex_src_for_ssa(nir_tex_src_lod, lod);
   nir_def_init(&read->instr, &read->def, 4, 32);
   nir_builder_instr_insert(b, &read->instr);
   return &read->def;
}

static nir_def *
gather_level(nir_builder *b, nir_def *image, nir_def *sampler, nir_def *coord,
             nir_def *base, nir_def *lod)
{
   nir_def *physical_level = nir_iadd(b, base, nir_f2u32(b, lod));
   nir_def *word1 = nir_channel(b, image, 1);
   nir_def *word2 = nir_channel(b, image, 2);
   nir_def *width = nir_ior(b, field(b, word1, ~C_00A004_WIDTH_LO),
                             nir_ishl_imm(b, field(b, word2, ~C_00A008_WIDTH_HI), 2));
   nir_def *height = field(b, word2, ~C_00A008_HEIGHT);
   width = nir_umax_imm(b, nir_ushr(b, nir_iadd_imm(b, width, 1), physical_level), 1);
   height = nir_umax_imm(b, nir_ushr(b, nir_iadd_imm(b, height, 1), physical_level), 1);
   nir_def *size = nir_u2f32(b, nir_vec2(b, width, height));
   nir_def *p = nir_fadd_imm(b, nir_fmul(b, nir_trim_vector(b, coord, 2), size), -0.5f);
   nir_def *f = nir_ffract(b, p);
   /* A gather at the original UV can round across a footprint boundary in
    * the texture unit while the FP32 weights still refer to the other side.
    * Gather at the midpoint of the four texels selected by floor(p). */
   nir_def *center = nir_fdiv(b, nir_fadd_imm(b, nir_ffloor(b, p), 1.0f), size);
   const bool array = coord->num_components == 3;
   nir_def *gather_coord = array
      ? nir_vec3(b, nir_channel(b, center, 0), nir_channel(b, center, 1), nir_channel(b, coord, 2))
      : center;

   nir_def *gather_sampler = nir_vector_insert_imm(b, sampler,
      nir_iand_imm(b, nir_channel(b, sampler, 0), C_008F30_TRUNC_COORD), 0);
   nir_def *gather = read_level(b, nir_texop_tg4, image, gather_sampler, gather_coord, lod);

   nir_def *x = nir_channel(b, f, 0);
   nir_def *y = nir_channel(b, f, 1);
   nir_def *top = interpolate(b, nir_channel(b, gather, 3), nir_channel(b, gather, 2), x);
   nir_def *bottom = interpolate(b, nir_channel(b, gather, 0), nir_channel(b, gather, 1), x);
   return interpolate(b, top, bottom, y);
}

static nir_def *
sample_array_level(nir_builder *b, nir_def *image, nir_def *sampler, nir_def *coord,
                   nir_def *base, nir_def *lod, nir_def *linear_texels)
{
   if (!linear_texels)
      return gather_level(b, image, sampler, coord, base, lod);

   nir_push_if(b, linear_texels);
   nir_def *linear = gather_level(b, image, sampler, coord, base, lod);
   nir_push_else(b, NULL);
   nir_def *nearest = nir_channel(b, read_level(b, nir_texop_txl, image, sampler, coord, lod), 0);
   nir_pop_if(b, NULL);
   return nir_if_phi(b, linear, nearest);
}

static nir_def *
query_implicit_lod(nir_builder *b, nir_def *image, nir_def *sampler, nir_def *coord)
{
   nir_tex_instr *query = nir_tex_instr_create(b->shader, 3);
   query->op = nir_texop_lod;
   query->sampler_dim = GLSL_SAMPLER_DIM_2D;
   query->is_array = true;
   query->coord_components = 2;
   query->dest_type = nir_type_float32;
   query->src[0] = nir_tex_src_for_ssa(nir_tex_src_texture_handle, image);
   query->src[1] = nir_tex_src_for_ssa(nir_tex_src_sampler_handle, sampler);
   query->src[2] = nir_tex_src_for_ssa(nir_tex_src_coord, nir_trim_vector(b, coord, 2));
   nir_def_init(&query->instr, &query->def, 2, 32);
   nir_builder_instr_insert(b, &query->instr);

   /* The second component already includes sampler bias but precedes LOD
    * clamps and mip selection, which are shared with the explicit path. */
   return nir_channel(b, &query->def, 1);
}

struct filter_sample {
   nir_def *image, *sampler, *coord, *requested;
   bool implicit;
};

static bool
filter_sample_info(nir_tex_instr *tex, bool fragment, bool red_only, struct filter_sample *sample)
{
   const bool implicit = tex->op == nir_texop_tex && fragment;
   const bool array = tex->is_array;
   if ((!implicit && tex->op != nir_texop_txl) || tex->sampler_dim != GLSL_SAMPLER_DIM_2D ||
       (!array && !fragment) ||
       tex->is_shadow || tex->is_sparse || tex->texture_non_uniform || tex->sampler_non_uniform ||
       tex->num_srcs != (implicit ? 3 : 4) || tex->dest_type != nir_type_float32 || tex->def.num_components != 4 ||
       (red_only && array && nir_def_components_read(&tex->def) != BITFIELD_BIT(0)))
      return false;

   nir_def *image = nir_get_tex_src(tex, nir_tex_src_texture_handle);
   nir_def *sampler = nir_get_tex_src(tex, nir_tex_src_sampler_handle);
   nir_def *coord = nir_get_tex_src(tex, nir_tex_src_coord);
   nir_def *requested = nir_get_tex_src(tex, nir_tex_src_lod);
   if (!image || image->num_components != 8 || !sampler || sampler->num_components != 4 ||
       !coord || coord->num_components != (array ? 3 : 2) || coord->bit_size != 32 ||
       (!implicit && (!requested || requested->bit_size != 32)))
      return false;

   *sample = (struct filter_sample){ image, sampler, coord, requested, implicit };
   return true;
}

struct filter_selection {
   nir_tex_instr *const *sites;
   unsigned count;
};

static bool
lower_sample(nir_builder *b, nir_tex_instr *tex, void *data)
{
   const struct filter_selection *selection = data;
   if (selection->count) {
      unsigned i = 0;
      while (i < selection->count && selection->sites[i] != tex)
         ++i;
      if (i == selection->count)
         return false;
   }
   struct filter_sample sample;
   if (!filter_sample_info(tex, b->shader->info.stage == MESA_SHADER_FRAGMENT, selection->count > 0, &sample))
      return false;

   nir_def *image = sample.image, *sampler = sample.sampler, *coord = sample.coord, *requested = sample.requested;
   const bool array = tex->is_array, implicit = sample.implicit;
   const bool mixed_array_filters = array && !selection->count;
   b->cursor = nir_before_instr(&tex->instr);
   /* Derivatives are evaluated in the sample's original control flow. The
    * descriptor-derived predicate is uniform for the supported handles. */
   if (implicit && array)
      requested = query_implicit_lod(b, image, sampler, coord);

   nir_def *word1 = nir_channel(b, image, 1);
   nir_def *word3 = nir_channel(b, image, 3);
   nir_def *sampler0 = nir_channel(b, sampler, 0);
   nir_def *sampler1 = nir_channel(b, sampler, 1);
   nir_def *sampler2 = nir_channel(b, sampler, 2);
   nir_def *sampler3 = nir_channel(b, sampler, 3);
   nir_def *mode = field(b, sampler2, ~C_008F38_MIP_FILTER);

   /* D16 shares this hardware format and may have the same swizzle. Like
    * R16, D16 cannot request weighted linear filtering under the advertised
    * features. Depth comparison and pure point samplers are excluded. */
   const uint32_t swizzle_mask = ~(C_00A00C_DST_SEL_X & C_00A00C_DST_SEL_Y &
                                   C_00A00C_DST_SEL_Z & C_00A00C_DST_SEL_W);
   const uint32_t swizzle_bits = S_00A00C_DST_SEL_X(V_008F1C_SQ_SEL_X) |
                                 S_00A00C_DST_SEL_Y(V_008F1C_SQ_SEL_0) |
                                 S_00A00C_DST_SEL_Z(V_008F1C_SQ_SEL_0) |
                                 S_00A00C_DST_SEL_W(V_008F1C_SQ_SEL_1);
   nir_def *type = field(b, word3, ~C_00A00C_TYPE);
   nir_def *supported_type = nir_ieq_imm(b, type, V_008F1C_SQ_RSRC_IMG_2D_ARRAY);
   if (!array) {
      /* Vulkan 2D views of array images also use the 2D_ARRAY descriptor.
       * The 2D instruction selects the view's layer from the descriptor. */
      supported_type = nir_ior(b, supported_type, nir_ieq_imm(b, type, V_008F1C_SQ_RSRC_IMG_2D));
   }
   nir_def *min_filter = field(b, sampler2, ~C_008F38_XY_MIN_FILTER);
   nir_def *mag_filter = field(b, sampler2, ~C_008F38_XY_MAG_FILTER);
   nir_def *linear_min = nir_ieq_imm(b, min_filter, V_008F38_SQ_TEX_XY_FILTER_BILINEAR);
   nir_def *linear_mag = nir_ieq_imm(b, mag_filter, V_008F38_SQ_TEX_XY_FILTER_BILINEAR);
   nir_def *eligible = nir_ieq_imm(b, field(b, word1, ~C_00A004_FORMAT_GFX10),
                                     V_008F0C_GFX11_FORMAT_16_UNORM);
   eligible = nir_iand(b, eligible, supported_type);
   eligible = nir_iand(b, eligible, nir_ieq_imm(b, nir_iand_imm(b, word3, swizzle_mask), swizzle_bits));
   if (!implicit || !array)
      eligible = nir_iand(b, eligible, nir_ieq_imm(b, field(b, sampler2, ~C_008F38_LOD_BIAS), 0));
   eligible = nir_iand(b, eligible, nir_ieq_imm(b, nir_iand_imm(b, sampler0,
      ~(C_008F30_FORCE_UNNORMALIZED & C_008F30_FILTER_MODE & C_008F30_DEPTH_COMPARE_FUNC)), 0));
   nir_def *address_x = field(b, sampler0, ~C_008F30_CLAMP_X);
   nir_def *address_y = field(b, sampler0, ~C_008F30_CLAMP_Y);
   nir_def *border = field(b, sampler3, ~C_008F3C_BORDER_COLOR_TYPE);
   nir_def *point = nir_ieq_imm(b, mode, V_008F38_SQ_TEX_MIP_FILTER_POINT);
   nir_def *trilinear = nir_ieq_imm(b, mode, V_008F38_SQ_TEX_MIP_FILTER_LINEAR);
   if (mixed_array_filters) {
      eligible = nir_iand(b, eligible, nir_ule_imm(b, min_filter, V_008F38_SQ_TEX_XY_FILTER_BILINEAR));
      eligible = nir_iand(b, eligible, nir_ule_imm(b, mag_filter, V_008F38_SQ_TEX_XY_FILTER_BILINEAR));
      eligible = nir_iand(b, eligible, nir_ior(b, trilinear, nir_ior(b, linear_min, linear_mag)));
   } else {
      eligible = nir_iand(b, eligible, nir_iand(b, linear_min, linear_mag));
   }
   if (array) {
      eligible = nir_iand(b, eligible, supported_address(b, address_x));
      eligible = nir_iand(b, eligible, supported_address(b, address_y));
      eligible = nir_iand(b, eligible, nir_ine_imm(b, border, V_008F3C_SQ_TEX_BORDER_COLOR_REGISTER));
      eligible = nir_iand(b, eligible, nir_ior(b, trilinear, point));
   } else {
      /* A single-level edge-clamped tile has no border contribution and its
       * identity-swizzled R16 result always substitutes G/B=0 and A=1. */
      const uint32_t levels_mask = ~(C_00A00C_BASE_LEVEL & C_00A00C_LAST_LEVEL_GFX10);
      eligible = nir_iand(b, eligible, nir_ieq_imm(b, nir_iand_imm(b, word3, levels_mask), 0));
      eligible = nir_iand(b, eligible, nir_ieq_imm(b, address_x, V_008F30_SQ_TEX_CLAMP_LAST_TEXEL));
      eligible = nir_iand(b, eligible, nir_ieq_imm(b, address_y, V_008F30_SQ_TEX_CLAMP_LAST_TEXEL));
      eligible = nir_iand(b, eligible, nir_ieq_imm(b, field(b, sampler0, ~C_008F30_MAX_ANISO_RATIO), 0));
      eligible = nir_iand(b, eligible, point);
   }
   eligible = nir_iand(b, eligible, nir_ieq_imm(b, nir_iand_imm(b, nir_channel(b, image, 5),
                                                               ~C_00A014_MIN_LOD_LO_GFX11), 0));
   eligible = nir_iand(b, eligible, nir_ieq_imm(b, nir_iand_imm(b, nir_channel(b, image, 6),
                                                               ~C_00A018_MIN_LOD_HI), 0));

   nir_push_if(b, eligible);
   /* Preserve addressing and border state. Each emulated tap reads an
    * integer mip selected by the shader, with sampler bias and clamps removed. */
   nir_def *point_sampler = nir_vec4(
      b, sampler0,
      nir_ior_imm(b, nir_iand_imm(b, sampler1, C_008F34_MIN_LOD_GFX6 & C_008F34_MAX_LOD_GFX6),
                 S_008F34_MAX_LOD_GFX6(15 << 8)),
      nir_ior_imm(b, nir_iand_imm(b, sampler2, C_008F38_XY_MIN_FILTER & C_008F38_XY_MAG_FILTER &
                                                 C_008F38_MIP_FILTER & C_008F38_LOD_BIAS),
                 S_008F38_MIP_FILTER(V_008F38_SQ_TEX_MIP_FILTER_POINT)),
      sampler3);
   nir_def *r;
   if (array) {
      nir_def *base = field(b, word3, ~C_00A00C_BASE_LEVEL);
      nir_def *last = field(b, word3, ~C_00A00C_LAST_LEVEL_GFX10);
      nir_def *min_lod = nir_fmul_imm(b, nir_u2f32(b, field(b, sampler1, ~C_008F34_MIN_LOD_GFX6)), 1.0f / 256);
      nir_def *max_lod = nir_fmul_imm(b, nir_u2f32(b, field(b, sampler1, ~C_008F34_MAX_LOD_GFX6)), 1.0f / 256);
      nir_def *sampler_lod = nir_fmin(b, nir_fmax(b, requested, min_lod), max_lod);
      /* Min/mag selection uses the sampler-clamped LOD even when the view
       * only exposes mip 0. All per-level reads use explicit integer LOD. */
      nir_def *linear_texels = mixed_array_filters
         ? nir_bcsel(b, nir_fgt_imm(b, sampler_lod, 0), linear_min, linear_mag) : NULL;
      nir_def *lod = nir_fmin(b, sampler_lod, nir_u2f32(b, nir_isub(b, last, base)));
      nir_def *floor = nir_ffloor(b, lod);
      nir_def *nearest = nir_fadd_imm(b, nir_fceil(b, nir_fadd_imm(b, lod, 0.5f)), -1.0f);
      nir_def *first = sample_array_level(b, image, point_sampler, coord, base,
                                          nir_bcsel(b, trilinear, floor, nearest), linear_texels);
      nir_def *weight = nir_fsub(b, lod, floor);
      nir_push_if(b, nir_iand(b, trilinear, nir_fneu_imm(b, weight, 0.0f)));
      nir_def *second = sample_array_level(b, image, point_sampler, coord, base,
                                           nir_fadd_imm(b, floor, 1.0f), linear_texels);
      nir_def *blend = interpolate(b, first, second, weight);
      nir_pop_if(b, NULL);
      r = nir_if_phi(b, blend, first);
   } else {
      /* Both min and mag are linear and the only level is mip 0. */
      r = gather_level(b, image, point_sampler, coord, nir_imm_int(b, 0), nir_imm_float(b, 0));
   }

   nir_def *emulated = nir_vec4(b, r, nir_imm_float(b, 0), nir_imm_float(b, 0), nir_imm_float(b, 1));
   nir_push_else(b, NULL);
   nir_tex_instr *original = nir_instr_as_tex(nir_instr_clone(b->shader, &tex->instr));
   nir_builder_instr_insert(b, &original->instr);
   nir_pop_if(b, NULL);
   nir_def_replace(&tex->def, nir_if_phi(b, emulated, &original->def));
   return true;
}

bool
radv_nir_lower_xclipse_r16_filter(nir_shader *shader, nir_tex_instr *const *only, unsigned count)
{
   /* The terrain pass must lower every selected site before the app can use
    * the original sampler. Validate the group before rewriting any NIR. */
   if (count > 1) {
      for (unsigned i = 0; i < count; ++i) {
         struct filter_sample sample;
         if (!only[i]->is_array || !filter_sample_info(only[i], true, true, &sample) ||
             sample.implicit || !nir_src_is_zero(nir_src_for_ssa(sample.requested)))
            return false;
      }
   }
   struct filter_selection selection = { only, count };
   return nir_shader_tex_pass(shader, lower_sample, nir_metadata_none, &selection);
}
