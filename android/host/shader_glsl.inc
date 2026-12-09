/* GLSL ES translation fixes shared by the PC tool and Android. */
static char *insert_before(const char *src, const char *anchor, const char *text)
{
    const char *at = strstr(src, anchor);
    size_t head = at ? (size_t)(at - src) : strlen(src), len = strlen(src), n = strlen(text);
    char *out = (char *)malloc(len + n + 1);
    memcpy(out, src, head);
    memcpy(out + head, text, n);
    strcpy(out + head + n, src + head);
    return out;
}

/* MojoShader's GLSL ES for ps_1_x reads texture coordinates through globals
 * initialized from io_ varyings it never declares (`vec4 ps_t0 = io_5_0;`),
 * and GLSL ES wants constant global initializers. Declare every io_ varying
 * the source uses and move such initializers to the start of main. */
static char *fix_pixel_varyings(const char *src)
{
    char decls[2048] = "", moved[2048] = "";
    size_t dn = 0, mn = 0;
    for (const char *p = strstr(src, "io_"); p; p = strstr(p + 3, "io_")) {
        if (p > src && (isalnum((unsigned char)p[-1]) || p[-1] == '_')) continue;
        unsigned u, i;
        if (sscanf(p, "io_%u_%u", &u, &i) != 2) continue;
        char decl[48];
        snprintf(decl, sizeof decl, "in highp vec4 io_%u_%u;", u, i);
        if (strstr(src, decl) || strstr(decls, decl)) continue;
        dn += (size_t)snprintf(decls + dn, sizeof decls - dn, "%s\n", decl);
    }
    size_t len = strlen(src);
    char *body = (char *)malloc(len + 1), *w = body;
    for (const char *line = src; *line;) {
        const char *end = strchr(line, '\n');
        size_t n = end ? (size_t)(end - line + 1) : strlen(line);
        char name[32];
        unsigned u, i;
        if (!strncmp(line, "vec4 ps_", 8) && sscanf(line, "vec4 %31[a-z_0-9] = io_%u_%u;", name, &u, &i) == 3) {
            w += sprintf(w, "vec4 %s;\n", name);
            mn += (size_t)snprintf(moved + mn, sizeof moved - mn, "\t%s = io_%u_%u;\n", name, u, i);
        } else {
            memcpy(w, line, n);
            w += n;
        }
        line += n;
    }
    *w = 0;
    if (!dn && !mn) return body;
    char *with_decls = insert_before(body, "void main()", decls);
    free(body);
    if (!mn) return with_decls;
    const char *mainp = strstr(with_decls, "void main()");
    const char *brace = mainp ? strchr(mainp, '{') : NULL;
    if (!brace) return with_decls;
    size_t at = (size_t)(brace + 1 - with_decls);
    char *out = (char *)malloc(strlen(with_decls) + mn + 2);
    memcpy(out, with_decls, at);
    out[at] = '\n';
    memcpy(out + at + 1, moved, mn);
    strcpy(out + at + 1 + mn, with_decls + at);
    free(with_decls);
    return out;
}

static char *patch_shader(const char *src, int pixel);

/* The colour reads MojoShader emits: texture2D, texture2DProj, texture2DLod, textureCube, ...
 * (not textureSize or textureGather). */
static int srgb_read_call(const char *name, size_t n)
{
    static const char *const shapes[] = { "", "2D", "Cube", "3D", "2DRect" }, *const kinds[] = { "", "Proj" },
        *const levels[] = { "", "Lod", "Grad" };
    if (n < 7 || strncmp(name, "texture", 7)) return 0;
    for (int s = 0; s < 5; ++s) for (int k = 0; k < 2; ++k) for (int l = 0; l < 3; ++l) {
        char full[32];
        snprintf(full, sizeof full, "texture%s%s%s", shapes[s], kinds[k], levels[l]);
        if (strlen(full) == n && !strncmp(name, full, n)) return 1;
    }
    return 0;
}

/* D3DSAMP_SRGBTEXTURE: every colour read of pixel sampler n becomes void_srgb(read, 1 << n), which
 * linearizes it when the draw's vpSrgb has bit n (d3d9_gl.c srgb_mask), and colour output 0 gets
 * void_srgb_write (patch_shader) for bit 16. The helper follows the default precision lines. */
static char *fix_srgb_reads(const char *src)
{
    size_t len = strlen(src), calls = 0;
    for (const char *p = strstr(src, "(ps_s"); p; p = strstr(p + 1, "(ps_s")) ++calls;
    char *body = (char *)malloc(len + calls * 24 + 1), *w = body;
    for (const char *p = src; *p;) {
        if (*p == 't' && (p == src || !(isalnum((unsigned char)p[-1]) || p[-1] == '_'))) {
            const char *q = p;
            while (isalnum((unsigned char)*q) || *q == '_') ++q;
            unsigned n = 0;
            int used = 0, read = *q == '(' && srgb_read_call(p, (size_t)(q - p)) &&
                sscanf(q + 1, "ps_s%u%n", &n, &used) == 1 && n < 16 && q[1 + used] == ',';
            if (read) {
                /* A depth comparison returns a float, never a colour. */
                char shadow[48];
                snprintf(shadow, sizeof shadow, "sampler2DShadow ps_s%u;", n);
                read = !strstr(src, shadow);
            }
            if (read) {
                const char *e = q;
                for (int depth = 0; *e; ++e) if (*e == '(') ++depth; else if (*e == ')' && --depth == 0) break;
                if (*e == ')') {
                    w += sprintf(w, "void_srgb(");
                    memcpy(w, p, (size_t)(e - p + 1));
                    w += e - p + 1;
                    w += sprintf(w, ", %u)", 1u << n);
                    p = e + 1;
                    continue;
                }
            }
            memcpy(w, p, (size_t)(q - p));
            w += q - p;
            p = q;
            continue;
        }
        *w++ = *p++;
    }
    *w = 0;
    const char *helper =
        "uniform highp int vpSrgb;\n"
        "vec4 void_srgb(vec4 c, highp int bit) {\n"
        "\tif ((vpSrgb & bit) == 0) return c;\n"
        "\treturn vec4(mix(pow((c.rgb + 0.055) * (1.0 / 1.055), vec3(2.4)), c.rgb * (1.0 / 12.92),\n"
        "\t\tvec3(lessThanEqual(c.rgb, vec3(0.04045)))), c.a);\n}\n";
    /* After the preamble: #version, #define and #extension lines and the default precisions. */
    const char *at = body;
    while (*at == '#' || !strncmp(at, "precision ", 10) || *at == '\n') {
        const char *end = strchr(at, '\n');
        if (!end) break;
        at = end + 1;
    }
    if (at == body || !*at) { free(body); return strdup(src); }
    size_t head = (size_t)(at - body);
    char *out = (char *)malloc(strlen(body) + strlen(helper) + 1);
    memcpy(out, body, head);
    strcpy(out + head, helper);
    strcpy(out + head + strlen(helper), body + head);
    free(body);
    return out;
}

static int alpha_test_mode(const uint32_t *rs)
{
    uint32_t func = rs[25], ref = rs[24] & 255u;
    /* Our clamped 8-bit alpha makes GEQUAL/0 and LEQUAL/255 pass for every finite output. */
    if (!rs[15] || func == 8 || (func == 7 && ref == 0) || (func == 4 && ref == 255)) return 0;
    return func >= 1 && func <= 7 ? (int)func : 9;
}

static char *alpha_test_source(const char *src, int mode)
{
    if (mode < 0 || mode > 7) return strdup(src);
    const char *begin = strstr(src, "uniform int vpAlphaFunc;\nuniform float vpAlphaRef;\nvoid void_alpha_test() {\n");
    const char *end_text = "\tif (!pass) discard;\n}\n";
    const char *end = begin ? strstr(begin, end_text) : NULL;
    if (!end) return strdup(src);
    end += strlen(end_text);
    char helper[512] = "";
    if (mode) {
        static const char *const compare[] = { "", "false", "a < vpAlphaRef", "a == vpAlphaRef",
            "a <= vpAlphaRef", "a > vpAlphaRef", "a != vpAlphaRef", "a >= vpAlphaRef" };
        snprintf(helper, sizeof helper, "uniform float vpAlphaRef;\nvoid void_alpha_test() {\n"
            "\tfloat a = floor(clamp(ps_oC0.a, 0.0, 1.0) * 255.0 + 0.5);\n"
            "\tbool pass = %s;\n\tif (!pass) discard;\n}\n", compare[mode]);
    }
    char *out = (char *)malloc(strlen(src) + strlen(helper) + 1), *w = out;
    memcpy(w, src, (size_t)(begin - src)); w += begin - src;
    if (mode) {
        strcpy(w, helper);
        strcpy(w + strlen(helper), end);
        return out;
    }
    const char *call = "void_alpha_test();";
    for (const char *p = end; *p;) {
        if (!strncmp(p, call, strlen(call))) p += strlen(call);
        else *w++ = *p++;
    }
    *w = 0;
    return out;
}

static char *fix_pixel_precision(const char *src)
{
    const char *old = "precision mediump float;", *at = strstr(src, old);
    if (!at) return strdup(src);
    /* Depth comparisons need D3D's float precision, including the texture read. */
    const char *precision = "precision highp float;\nprecision highp sampler2D;\n"
                            "precision highp samplerCube;\nprecision highp sampler3D;";
    size_t head = (size_t)(at - src);
    char *out = (char *)malloc(strlen(src) + strlen(precision) + 1);
    memcpy(out, src, head);
    strcpy(out + head, precision);
    strcpy(out + head + strlen(precision), at + strlen(old));
    return out;
}

static char *fix_color_shadow(const char *src)
{
    const char *compare = "\tps_r0.xyz = ((ps_r0.w > 0.5) ? ps_r0.xyz : ps_r1.xyz);";
    /* The verified H5 terrain shadow shader stores depth in an RGBA8 atlas's alpha. */
    if (!strstr(src, "uniform sampler2D ps_s1;") ||
        !strstr(src, "ps_r0.w = clamp((ps_t1.w + -ps_t2.z) * 4.0, 0.0, 1.0);") ||
        !strstr(src, "ps_r0.w = ps_c4.w + ps_r0.w;") || !strstr(src, compare)) return strdup(src);
    const char *helper =
        "float vpShadowCoverage(vec2 uv, float reference, float bias) {\n"
        " vec2 size = vec2(textureSize(ps_s1, 0)), p = uv * size - 0.5;\n"
        " vec2 f = fract(p);\n"
        " vec4 depths = textureGather(ps_s1, uv, 3).wzxy;\n"
        " vec4 lit = vec4(greaterThan(vec4(bias) + clamp((depths - reference) * 4.0, 0.0, 1.0), vec4(0.5)));\n"
        " return mix(mix(lit.x, lit.y, f.x), mix(lit.z, lit.w, f.x), f.y);\n}\n";
    char *with_helper = insert_before(src, "void main()", helper);
    const char *at = strstr(with_helper, compare);
    const char *filtered = "\tps_r0.xyz = mix(ps_r1.xyz, ps_r0.xyz, vpShadowCoverage(io_5_1.xy, ps_t2.z, ps_c4.w));";
    size_t head = (size_t)(at - with_helper);
    char *out = (char *)malloc(strlen(with_helper) + strlen(filtered) + 1);
    memcpy(out, with_helper, head);
    strcpy(out + head, filtered);
    strcpy(out + head + strlen(filtered), at + strlen(compare));
    free(with_helper);
    return out;
}


/* vs_1_x writes the address register with mov, which MojoShader emits as a
 * plain float-to-int assignment (`vs_a0.x = vs_r0.x;`) that GLSL rejects.
 * D3D floors the value there (Wine does the same); mova keeps its own
 * rounding and is already an int expression. */
static char *fix_address_moves(const char *src)
{
    size_t len = strlen(src);
    char *out = (char *)malloc(len * 2 + 64), *w = out;
    for (const char *line = src; *line;) {
        const char *end = strchr(line, '\n');
        size_t n = end ? (size_t)(end - line + 1) : strlen(line);
        const char *p = line;
        while (*p == '\t' || *p == ' ') ++p;
        char mask[8];
        int prefix = 0;
        if (sscanf(p, "vs_a0.%7[xyzw] = %n", mask, &prefix) == 1 && prefix > 0 &&
            strncmp(p + prefix, "int(", 4) && strncmp(p + prefix, "ivec", 4)) {
            const char *expr = p + prefix, *semi = strchr(expr, ';');
            if (semi && semi < line + n) {
                size_t comps = strlen(mask);
                w += sprintf(w, "%.*s", (int)(p - line), line);
                if (comps == 1) w += sprintf(w, "vs_a0.%s = int(floor(%.*s));\n", mask, (int)(semi - expr), expr);
                else w += sprintf(w, "vs_a0.%s = ivec%zu(floor(%.*s));\n", mask, comps, (int)(semi - expr), expr);
                line += n;
                continue;
            }
        }
        memcpy(w, line, n);
        w += n;
        line += n;
    }
    *w = 0;
    return out;
}

static char *patch_source(const char *original, int pixel)
{
    char *out;
    if (!pixel) {
        char *fixed = fix_address_moves(original);
        out = patch_shader(fixed, 0);
        free(fixed);
    } else {
        char *precise = fix_pixel_precision(original);
        char *fixed = fix_pixel_varyings(precise);
        free(precise);
        char *shadow = fix_color_shadow(fixed);
        free(fixed);
        char *srgb = fix_srgb_reads(shadow);
        free(shadow);
        out = patch_shader(srgb, 1);
        free(srgb);
    }
    /* Gather needs 3.10, and linked stages (including fixed-function halves) must agree. */
    if (!strncmp(out, "#version 300 es", 15)) memcpy(out, "#version 310 es", 15);
    return out;
}

static char *patch_shader(const char *src, int pixel)
{
    size_t len = strlen(src), returns = 0;
    for (const char *r = strstr(src, "return;"); r; r = strstr(r + 7, "return;")) ++returns;
    char *out = (char *)malloc(len * 2 + returns * 64 + 2048);
    char *w = out;
    if (!pixel) {
        const char *decl = strstr(src, "uniform float vpFlip;");
        const char *flip = strstr(src, "gl_Position.y = gl_Position.y * vpFlip;");
        if (!decl || !flip) { strcpy(out, src); return out; }
        size_t a = (size_t)(decl - src) + strlen("uniform float vpFlip;");
        memcpy(w, src, a); w += a;
        w += sprintf(w, "\nuniform vec2 vpHalfPixel;");
        size_t b = (size_t)(flip - src) + strlen("gl_Position.y = gl_Position.y * vpFlip;");
        memcpy(w, src + a, b - a); w += b - a;
        w += sprintf(w, "\n\tgl_Position.xy += vpHalfPixel * gl_Position.w;");
        strcpy(w, src + b);
        return out;
    }
    /* Pixel: find colour output 0 and main's body. */
    const char *mainp = strstr(src, "void main()");
    const char *out0 = strstr(src, "ps_oC0");
    if (!mainp || !out0) { strcpy(out, src); return out; }
    size_t head = (size_t)(mainp - src);
    memcpy(w, src, head); w += head;
    if (strstr(src, "uniform highp int vpSrgb;"))
        w += sprintf(w,
            "void void_srgb_write() {\n"
            "\tif ((vpSrgb & 65536) == 0) return;\n"
            "\tvec3 c = clamp(ps_oC0.rgb, 0.0, 1.0);\n"
            "\tps_oC0.rgb = mix(1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, c * 12.92, vec3(lessThanEqual(c, vec3(0.0031308))));\n"
            "}\n");
    else
        w += sprintf(w, "void void_srgb_write() {}\n");
    w += sprintf(w,
        "uniform int vpAlphaFunc;\nuniform float vpAlphaRef;\n"
        "void void_alpha_test() {\n"
        "\tfloat a = floor(clamp(ps_oC0.a, 0.0, 1.0) * 255.0 + 0.5);\n"
        "\tbool pass = true;\n"
        "\tif (vpAlphaFunc == 1) pass = false;\n"
        "\telse if (vpAlphaFunc == 2) pass = a < vpAlphaRef;\n"
        "\telse if (vpAlphaFunc == 3) pass = a == vpAlphaRef;\n"
        "\telse if (vpAlphaFunc == 4) pass = a <= vpAlphaRef;\n"
        "\telse if (vpAlphaFunc == 5) pass = a > vpAlphaRef;\n"
        "\telse if (vpAlphaFunc == 6) pass = a != vpAlphaRef;\n"
        "\telse if (vpAlphaFunc == 7) pass = a >= vpAlphaRef;\n"
        "\tif (!pass) discard;\n}\n");
    /* Copy main, rewriting each `return;` at any depth inside it. */
    const char *p = mainp;
    const char *brace = strchr(p, '{');
    if (!brace) { strcpy(w, p); return out; }
    memcpy(w, p, (size_t)(brace - p + 1)); w += brace - p + 1;
    int depth = 1;
    p = brace + 1;
    while (*p && depth > 0) {
        if (*p == '{') ++depth;
        else if (*p == '}') { if (--depth == 0) break; }
        if (!strncmp(p, "return;", 7) && (p == src || !isalnum((unsigned char)p[-1]))) {
            w += sprintf(w, "{ void_srgb_write(); void_alpha_test(); return; }");
            p += 7;
            continue;
        }
        *w++ = *p++;
    }
    /* A main without a trailing return still needs the test. */
    w += sprintf(w, "\tvoid_srgb_write();\n\tvoid_alpha_test();\n");
    strcpy(w, p);
    return out;
}
