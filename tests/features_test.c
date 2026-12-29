/* Unit tests for our new features:
 *  - ftshader.c (defaults, normal welding, draw classification, additive blend)
 *  - updater_compare_versions / updater_parse_release (semver + GitHub Release JSON) */
#include "../src/host/ftshader.h"
#include "../src/host/updater.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static void test_ftshader(void) {
    float proj[4];
    ft_proj_for(480.0f / 272.0f, 40.0f, proj);
    assert(proj[0] > 0.5f && proj[1] > 0.3f && proj[3] > 0.0f);

    ft_effect fx;
    double view[4] = { 0, 0, 1280, 720 };
    ft_effect_defaults(&fx, proj, view, 1280, 720, 7);
    assert(fabsf(fx.shading - 1.0f) < 1e-4f);
    assert(fabsf(fx.specular - 0.8f) < 1e-4f);
    assert(fabsf(fx.bloom - 0.2f) < 1e-4f);
    assert(fabsf(fx.exposure - 0.88f) < 1e-4f);
    assert(fabsf(fx.saturation - 1.3f) < 1e-4f);
    assert(fabsf(fx.contrast - 0.3f) < 1e-4f);
    assert(fabsf(fx.noise_frame - 7.0f) < 1e-4f);

    vertex v[3] = {
        { .pos = { 120.0f, 100.0f, 1000.0f, 1.0f } },
        { .pos = { 360.0f, 100.0f, 1000.0f, 1.0f } },
        { .pos = { 240.0f, 200.0f, 1000.0f, 1.0f } },
    };
    float norms[3][3];
    float tri_sz = 0.0f;
    ft_compute_normals(v, 0, 3, proj, norms, &tri_sz);
    assert(tri_sz > 0.0f);
    for (int i = 0; i < 3; i++) {
        const float len = sqrtf(norms[i][0] * norms[i][0] + norms[i][1] * norms[i][1] + norms[i][2] * norms[i][2]);
        assert(fabsf(len - 1.0f) < 1e-3f);
    }

    int part = -1;
    float lit = 0, add = 0, dancer = 0;
    /* Additive: BLEND_ON | op=0 (ADD) | dst=FIX (10) | constant=0xFFFFFF */
    ft_classify_draw(6, 0, BLEND_ON | (2u << 4) | (10u << 8), 0xFFFFFFu, DEPTH_WRITE, 0.05f, 0, 0.0f, &part, &lit, &add, &dancer);
    assert(add > 0.5f && lit < 0.5f);
    /* Non-additive (dst = ONE_MINUS_SRC_COLOR = 1) must NOT be misclassified as additive */
    ft_classify_draw(0x4E * 3, 0, BLEND_ON | (2u << 4) | (1u << 8), 0x000000u, DEPTH_WRITE, 0.005f, 0, 0.0f, &part, &lit, &add, &dancer);
    assert(add < 0.5f && lit > 0.5f && part == FT_PART_BROW && dancer > 0.5f);
    /* Iris check */
    ft_classify_draw(0x52 * 3, 0, 0, 0, DEPTH_WRITE, 0.015f, 0, 0.0f, &part, &lit, &add, &dancer);
    assert(part == FT_PART_IRIS && dancer > 0.5f);
    printf("test_ftshader: PASS\n");
}

static void test_updater_logic(void) {
    assert(updater_compare_versions("v1.2.0", "1.1.9") > 0);
    assert(updater_compare_versions("1.0.0", "v1.0.0") == 0);
    assert(updater_compare_versions("1.0.1", "1.0.2") < 0);
    assert(updater_compare_versions("2.0.0", "1.99.99") > 0);

    const char *sample_json =
        "{\"tag_name\":\"v2.3.4\",\"html_url\":\"https://github.com/figamin/megpoid-recomp/releases/tag/v2.3.4\","
        "\"assets\":["
        "{\"browser_download_url\":\"https://github.com/figamin/megpoid-recomp/releases/download/v2.3.4/Megpoid-windows-x64-setup.exe\"},"
        "{\"browser_download_url\":\"https://github.com/figamin/megpoid-recomp/releases/download/v2.3.4/Megpoid-mac-arm64.dmg\"}"
        "]}";
    char tag[64], html[256], asset[512];
    assert(updater_parse_release(sample_json, "mac-arm64.dmg", tag, sizeof tag, html, sizeof html, asset, sizeof asset));
    assert(strcmp(tag, "v2.3.4") == 0);
    assert(strstr(html, "releases/tag/v2.3.4") != NULL);
    assert(strstr(asset, "Megpoid-mac-arm64.dmg") != NULL);

    assert(updater_parse_release(sample_json, "windows-x64-setup.exe", tag, sizeof tag, html, sizeof html, asset, sizeof asset));
    assert(strstr(asset, "windows-x64-setup.exe") != NULL);
    printf("test_updater_logic: PASS\n");
}

int main(void) {
    test_ftshader();
    test_updater_logic();
    return 0;
}
