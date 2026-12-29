/* Project Diva Future Tone style shader parameters and CPU helpers,
 * reconstructed from ftshader.dll (SHA-256 d56aa3c605dff5cf72e138aa4a1f606cbab35dc9a20475a243d72f1ba7069e15). */
#ifndef MEGPOID_FTSHADER_H
#define MEGPOID_FTSHADER_H

#include "gpu.h"
#include <stdint.h>

enum {
    FT_PART_OTHER     = 0,
    FT_PART_IRIS      = 1,
    FT_PART_BROW      = 2,
    FT_PART_EYE_WHITE = 3,
    FT_PART_GEM       = 4,
    FT_PART_BUCKLE    = 5,
    FT_PART_SKIRT     = 6,
};

/* Matches cbuffer Effect : register(b3) in ftshader.dll's SHADER resource (16-byte aligned). */
typedef struct {
    float proj[4];                  /* 1/P00, 1/P11, A, B with depth = A + B / w */
    float viewport[4];              /* x, y, width, height in pixels */
    float source_size[4];           /* width, height, 1/width, 1/height */

    float shading, specular, rim, emissive;
    float bloom, bloom_threshold, exposure, saturation;
    float ao, contact_shadow, contrast, noise_frame;
    float lit, additive, stage_light, dancer;
    float hair, cloth, eyes;
    int32_t part;
    float reflections, tint, bloom_threshold_stage, fakehdr;
    float triangle_size;
    float pad[3];
} ft_effect;

/* All 22 user-tunable defaults extracted from ftshader.dll at 0x1d23d9560. */
typedef struct {
    float enabled;
    float hotkey;
    float shading;
    float specular;
    float rim;
    float hair;
    float cloth;
    float eyes;
    float reflections;
    float tint;
    float stage;
    float bloom;
    float bloom_threshold;
    float bloom_threshold_stage;
    float emissive;
    float ao;
    float contact_shadow;
    float exposure;
    float saturation;
    float contrast;
    float fakehdr;
    float fov;
} ft_params;

extern const ft_params FT_DEFAULTS;

/* Compute default projection vector (1/P00, 1/P11, A, B) for the given aspect ratio and FOV. */
void ft_proj_for(float aspect, float fov_deg, float out[4]);

/* Fill an ft_effect with FT_DEFAULTS and the given viewport / target dimensions. */
void ft_effect_defaults(ft_effect *fx, const float proj[4], const double view[4], int tw, int th, int frame_index);

/* Fit PSP depth projection (proj[2]=A, proj[3]=B where z/w = A + B/w) from non-flat 3D vertices.
 * Matches ftshader.dll FUN_1d23d2db0. */
void ft_fit_depth_proj(const vertex *v, int count, float proj[4]);

/* Compute smooth welded view-space normals, mean 3D triangle area, and count of non-flat 3D triangles.
 * `out_n` must have room for `count` normals (indexed 0..count-1 relative to `first`). */
void ft_compute_normals(const vertex *v, int first, int count, const float proj[4], float (*out_n)[3],
                        float *out_avg_area, int *out_3d_tris);

/* Classify a draw into FT_PART_*, lit, additive, dancer, and calibrated tri_size (from FUN_1d23d4e20). */
void ft_classify_draw(int count, int through, uint32_t blend, uint32_t constant, uint8_t depth,
                      float avg_area, int tris_3d, float scale, int prev_tris,
                      int *out_part, float *out_lit, float *out_additive, float *out_dancer, float *out_tri_size);

#endif
