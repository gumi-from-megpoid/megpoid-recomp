/* See ftshader.h. */
#include "ftshader.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

const ft_params FT_DEFAULTS = {
    .enabled               = 1.0f,
    .hotkey                = 119.0f, /* VK_F8 */
    .shading               = 1.0f,
    .specular              = 0.8f,
    .rim                   = 0.4f,
    .hair                  = 1.0f,
    .cloth                 = 1.0f,
    .eyes                  = 1.0f,
    .reflections           = 1.0f,
    .tint                  = 1.2f,
    .stage                 = 0.74f,
    .bloom                 = 0.2f,
    .bloom_threshold       = 0.9f,
    .bloom_threshold_stage = 0.4f,
    .emissive              = 1.15f,
    .ao                    = 0.75f,
    .contact_shadow        = 0.6f,
    .exposure              = 0.88f,
    .saturation            = 1.3f,
    .contrast              = 0.3f,
    .fakehdr               = 1.0f,
    .fov                   = 40.0f,
};

void ft_proj_for(float aspect, float fov_deg, float out[4]) {
    const float rad = fov_deg * 0.01745329251994329577f;
    const float tan_half = tanf(rad * 0.5f);
    if (aspect < 0.1f) aspect = 480.0f / 272.0f;
    out[0] = tan_half * aspect;  /* 1/P00 */
    out[1] = tan_half;           /* 1/P11 */
    /* Standard PSP 16-bit depth approximation: depth = A + B / w */
    out[2] = 0.0f;
    out[3] = 0.0128f;
}

void ft_effect_defaults(ft_effect *fx, const float proj[4], const double view[4], int tw, int th, int frame_index) {
    memset(fx, 0, sizeof *fx);
    memcpy(fx->proj, proj, sizeof fx->proj);
    fx->viewport[0] = (float)view[0];
    fx->viewport[1] = (float)view[1];
    fx->viewport[2] = (float)(view[2] > 0 ? view[2] : 1);
    fx->viewport[3] = (float)(view[3] > 0 ? view[3] : 1);
    fx->source_size[0] = (float)(tw > 0 ? tw : 1);
    fx->source_size[1] = (float)(th > 0 ? th : 1);
    fx->source_size[2] = 1.0f / fx->source_size[0];
    fx->source_size[3] = 1.0f / fx->source_size[1];

    fx->shading               = FT_DEFAULTS.shading;
    fx->specular              = FT_DEFAULTS.specular;
    fx->rim                   = FT_DEFAULTS.rim;
    fx->emissive              = FT_DEFAULTS.emissive;
    fx->bloom                 = FT_DEFAULTS.bloom;
    fx->bloom_threshold       = FT_DEFAULTS.bloom_threshold;
    fx->exposure              = FT_DEFAULTS.exposure;
    fx->saturation            = FT_DEFAULTS.saturation;
    fx->ao                    = FT_DEFAULTS.ao;
    fx->contact_shadow        = FT_DEFAULTS.contact_shadow;
    fx->contrast              = FT_DEFAULTS.contrast;
    fx->noise_frame           = (float)(frame_index & 63);
    fx->lit                   = 0.0f;
    fx->additive              = 0.0f;
    fx->stage_light           = FT_DEFAULTS.stage;
    fx->dancer                = 0.0f;
    fx->hair                  = FT_DEFAULTS.hair;
    fx->cloth                 = FT_DEFAULTS.cloth;
    fx->eyes                  = FT_DEFAULTS.eyes;
    fx->part                  = FT_PART_OTHER;
    fx->reflections           = FT_DEFAULTS.reflections;
    fx->tint                  = FT_DEFAULTS.tint;
    fx->bloom_threshold_stage = FT_DEFAULTS.bloom_threshold_stage;
    fx->fakehdr               = FT_DEFAULTS.fakehdr;
    fx->triangle_size         = 0.0f;
}

static void view_pos(const vertex *v, const float proj[4], float out[3]) {
    const float w = fabsf(v->pos[3]) > 1e-6f ? v->pos[3] : 1.0f;
    const float cx = v->pos[0] / 240.0f - v->pos[3];
    const float cy = v->pos[3] - v->pos[1] / 136.0f;
    out[0] = cx * proj[0];
    out[1] = cy * proj[1];
    out[2] = -w;
}

/* Simple spatial weld hash for smooth vertex normals (matches FUN_1d23d2db0 behavior). */
typedef struct {
    int32_t qx, qy, qz;
    float nx, ny, nz;
    int used;
} weld_entry;

static uint32_t hash_q(int32_t x, int32_t y, int32_t z) {
    uint32_t h = (uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ (uint32_t)z * 83492791u;
    h ^= h >> 16;
    return h;
}

void ft_fit_depth_proj(const vertex *v, int count, float proj[4]) {
    if (!v || count < 3) return;
    const int tris = count / 3;
    const vertex *v_near = NULL;
    const vertex *v_far = NULL;
    for (int t = 0; t < tris; t++) {
        const vertex *a = &v[t * 3];
        const vertex *b = &v[t * 3 + 1];
        const vertex *c = &v[t * 3 + 2];
        const float w0 = a->pos[3];
        const float tol = fabsf(w0) * 1e-5f;
        if (!(fabsf(b->pos[3] - w0) > tol || fabsf(c->pos[3] - w0) > tol)) continue;
        const vertex *vs[3] = { a, b, c };
        for (int k = 0; k < 3; k++) {
            const float w = vs[k]->pos[3];
            if (w <= 0.001f) continue;
            if (!v_near || w < v_near->pos[3]) v_near = vs[k];
            if (!v_far || w >= v_far->pos[3]) v_far = vs[k];
        }
    }
    if (v_near && v_far && v_near->pos[3] * 1.001f < v_far->pos[3]) {
        const float inv_far = 1.0f / v_far->pos[3];
        const float inv_near = 1.0f / v_near->pos[3];
        const float z_near = (v_near->pos[2] / 65535.0f) * inv_near;
        const float z_far = (v_far->pos[2] / 65535.0f) * inv_far;
        const float B = (z_near - z_far) / (inv_near - inv_far);
        const float A = z_near - B * inv_near;
        proj[2] = A;
        proj[3] = B;
    }
}

void ft_compute_normals(const vertex *v, int first, int count, const float proj[4], float (*out_n)[3],
                        float *out_avg_area, int *out_3d_tris) {
    if (out_avg_area) *out_avg_area = 0.0f;
    if (out_3d_tris) *out_3d_tris = 0;
    if (!v || !out_n || count < 3) {
        if (out_n && count > 0) {
            for (int i = 0; i < count; i++) {
                out_n[i][0] = 0.0f;
                out_n[i][1] = 0.0f;
                out_n[i][2] = 1.0f;
            }
        }
        return;
    }

    const int tris = count / 3;
    double area_sum = 0.0;
    int tris_3d = 0;

    /* Pick a power-of-two table large enough for welding without excessive memory. */
    int cap = 16;
    while (cap < count * 2 && cap < (1 << 16)) cap <<= 1;
    const uint32_t mask = (uint32_t)(cap - 1);
    weld_entry *table = calloc((size_t)cap, sizeof *table);

    for (int t = 0; t < tris; t++) {
        const int i0 = t * 3;
        const float w0 = v[first + i0].pos[3];
        const float w1 = v[first + i0 + 1].pos[3];
        const float w2 = v[first + i0 + 2].pos[3];
        const float tol = fabsf(w0) * 1e-5f;
        const int is_3d = (fabsf(w1 - w0) > tol) || (fabsf(w2 - w0) > tol);

        if (!is_3d) {
            for (int k = 0; k < 3; k++) {
                out_n[i0 + k][0] = 0.0f;
                out_n[i0 + k][1] = 0.0f;
                out_n[i0 + k][2] = 0.0f;
            }
            continue;
        }
        tris_3d++;

        float p0[3], p1[3], p2[3];
        view_pos(&v[first + i0],     proj, p0);
        view_pos(&v[first + i0 + 1], proj, p1);
        view_pos(&v[first + i0 + 2], proj, p2);

        const float e1x = p1[0] - p0[0], e1y = p1[1] - p0[1], e1z = p1[2] - p0[2];
        const float e2x = p2[0] - p0[0], e2y = p2[1] - p0[1], e2z = p2[2] - p0[2];

        const float nx = e1y * e2z - e1z * e2y;
        const float ny = e1z * e2x - e1x * e2z;
        const float nz = e1x * e2y - e1y * e2x;

        const float area2 = sqrtf(nx * nx + ny * ny + nz * nz);
        if (area2 > 1e-12f && isfinite(area2)) area_sum += (double)(area2 * 0.5f);

        const float *ps[3] = { p0, p1, p2 };
        for (int k = 0; k < 3; k++) {
            out_n[i0 + k][0] = nx;
            out_n[i0 + k][1] = ny;
            out_n[i0 + k][2] = nz;
            if (!table) continue;
            const int32_t qx = (int32_t)lrintf(ps[k][0] * 1024.0f);
            const int32_t qy = (int32_t)lrintf(ps[k][1] * 1024.0f);
            const int32_t qz = (int32_t)lrintf(ps[k][2] * 1024.0f);
            uint32_t slot = hash_q(qx, qy, qz) & mask;
            for (int probe = 0; probe < 16; probe++) {
                weld_entry *e = &table[slot];
                if (!e->used) {
                    e->used = 1;
                    e->qx = qx; e->qy = qy; e->qz = qz;
                    e->nx = nx; e->ny = ny; e->nz = nz;
                    break;
                }
                if (e->qx == qx && e->qy == qy && e->qz == qz) {
                    e->nx += nx; e->ny += ny; e->nz += nz;
                    break;
                }
                slot = (slot + 1u) & mask;
            }
        }
    }

    /* Resolve welded normals and normalize. */
    for (int i = 0; i < count; i++) {
        float nx = out_n[i][0], ny = out_n[i][1], nz = out_n[i][2];
        if (table && i < tris * 3) {
            float p[3];
            view_pos(&v[first + i], proj, p);
            const int32_t qx = (int32_t)lrintf(p[0] * 1024.0f);
            const int32_t qy = (int32_t)lrintf(p[1] * 1024.0f);
            const int32_t qz = (int32_t)lrintf(p[2] * 1024.0f);
            uint32_t slot = hash_q(qx, qy, qz) & mask;
            for (int probe = 0; probe < 16; probe++) {
                const weld_entry *e = &table[slot];
                if (!e->used) break;
                if (e->qx == qx && e->qy == qy && e->qz == qz) {
                    const float d = e->nx * nx + e->ny * ny + e->nz * nz;
                    if (d > 0.0f) { nx = e->nx; ny = e->ny; nz = e->nz; }
                    break;
                }
                slot = (slot + 1u) & mask;
            }
        }
        const float len = sqrtf(nx * nx + ny * ny + nz * nz);
        if (len > 1e-12f) {
            out_n[i][0] = nx / len;
            out_n[i][1] = ny / len;
            out_n[i][2] = nz / len;
        } else {
            out_n[i][0] = 0.0f;
            out_n[i][1] = 0.0f;
            out_n[i][2] = 0.0f;
        }
    }

    free(table);
    if (out_avg_area) *out_avg_area = tris_3d > 0 ? (float)(area_sum / (double)tris_3d) : 0.0f;
    if (out_3d_tris) *out_3d_tris = tris_3d;
}

static float dancer_from_tri_size(float tri_size) {
    const float v = sqrtf(fmaxf(tri_size, 1e-6f) * 5.0f);
    float d = 1.0f - v * 0.6666667f;
    if (d < 0.0f) d = 0.0f;
    if (d > 1.0f) d = 1.0f;
    return d;
}

void ft_classify_draw(int count, int through, uint32_t blend, uint32_t constant, uint8_t depth,
                      float avg_area, int tris_3d, float scale, int prev_tris,
                      int *out_part, float *out_lit, float *out_additive, float *out_dancer, float *out_tri_size) {
    const int tris = count / 3;
    const int blend_on = (blend & BLEND_ON) != 0;
    const int dst_f = (blend >> 8) & 0xF;
    const int op = (blend >> 12) & 0xF;
    /* PSP GE additive blending: op == ADD (0) and dst == FIX (10) with white constant (1.0). */
    const int additive = blend_on && op == 0 && (dst_f == 10 && (constant & 0xFFFFFFu) == 0xFFFFFFu);
    const int depth_write = (depth & DEPTH_WRITE) != 0;

    int part = FT_PART_OTHER;
    float lit = 0.0f;
    float dancer = 0.0f;
    float tri_size = scale * avg_area;

    if (!through && tris_3d > 0 && !additive && depth_write) {
        lit = 1.0f;
        /* Exact classification rules from ftshader.dll FUN_1d23d4e20: */
        if (tris == 0x10 && prev_tris == 0x4E && avg_area > 1e-6f) {
            tri_size = 0.0128f;
            dancer = dancer_from_tri_size(tri_size);
            part = (dancer >= 0.5f) ? FT_PART_IRIS : FT_PART_OTHER;
        } else {
            if (tris == 0x35C0 || tris == 0x1980) {
                tri_size *= 16.0f;
            }
            dancer = dancer_from_tri_size(tri_size);
            if (dancer >= 0.5f) {
                if (tris == 0x35C || tris == 0x35C0) tri_size = 0.034f;
                else if (tris == 0x198 || tris == 0x1980) tri_size = 0.0118f;
            }
            if (tris == 0x4E) {
                part = (tri_size < 0.007f) ? FT_PART_BROW : FT_PART_OTHER;
            } else if (tris == 0x52) {
                part = (tri_size < 0.022f) ? FT_PART_GEM : FT_PART_OTHER;
            } else if (tris == 0x10 && prev_tris == 0xA4) {
                part = FT_PART_BUCKLE;
            } else if (tris == 0x8A && prev_tris == 0x10) {
                part = FT_PART_SKIRT;
            }
        }
    }

    if (out_part) *out_part = part;
    if (out_lit) *out_lit = lit;
    if (out_additive) *out_additive = (!through && additive) ? 1.0f : 0.0f;
    if (out_dancer) *out_dancer = dancer;
    if (out_tri_size) *out_tri_size = tri_size;
}
