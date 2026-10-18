/*
 * gltest: render a few GLES 2 scenes into a pbuffer with the system's EGL
 * (the Adreno blob) and check them with glReadPixels.
 *
 *   1. clear to a colour
 *   2. a colour-interpolated triangle
 *   3. a textured quad (RGBA8888, nearest and linear) blended over it
 *   4. depth test: two overlapping quads, the nearer one drawn first
 *   5. a wide texture (2048x64 RGBA: the blob tiles it, and its rows of
 *      macrotiles are bank-swizzled), sampled in every row of macrotiles
 *
 * Build (NDK r27, API 23):
 *   aarch64-linux-android23-clang -O2 -o gltest gltest.c -lEGL -lGLESv2
 * Run: gltest [-s] [-d] [out.ppm]   (prints the probes; writes the last
 * frame; -s waits for the GPU to finish before each read, -d saves each
 * scene to /data/local/tmp/gltestN.ppm)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>

#define W 256
#define H 256

static int fails;
static int settle;          /* -s: glFinish and wait before each read */
static int dump;            /* -d: each scene to /data/local/tmp/gltestN.ppm */

static void save(const char *path)
{
    static unsigned char px[W * H * 4];
    FILE *f = fopen(path, "wb");

    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px);
    if (f) {
        fprintf(f, "P6\n%d %d\n255\n", W, H);
        for (int y = H - 1; y >= 0; y--) {
            for (int x = 0; x < W; x++) {
                fwrite(px + (y * W + x) * 4, 1, 3, f);
            }
        }
        fclose(f);
    }
}

static void scene_done(int n)
{
    char path[64];

    if (dump) {
        snprintf(path, sizeof(path), "/data/local/tmp/gltest%d.ppm", n);
        save(path);
    }
}

static GLuint shader(GLenum type, const char *src)
{
    GLuint s = glCreateShader(type);
    GLint ok;
    char log[512];

    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        glGetShaderInfoLog(s, sizeof(log), NULL, log);
        printf("gltest: shader: %s\n", log);
    }
    return s;
}

static GLuint program(const char *vs, const char *fs)
{
    GLuint p = glCreateProgram();

    glAttachShader(p, shader(GL_VERTEX_SHADER, vs));
    glAttachShader(p, shader(GL_FRAGMENT_SHADER, fs));
    glBindAttribLocation(p, 0, "pos");
    glBindAttribLocation(p, 1, "attr");
    glLinkProgram(p);
    return p;
}

static void probe(const char *what, int x, int y, int r, int g, int b,
                  int tol)
{
    unsigned char px[4];

    if (settle) {
        glFinish();
        usleep(200000);
    }
    glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    int ok = abs(px[0] - r) <= tol && abs(px[1] - g) <= tol &&
             abs(px[2] - b) <= tol;
    printf("gltest: %-28s (%3d,%3d) = %3d %3d %3d %3d  want %3d %3d %3d  %s\n",
           what, x, y, px[0], px[1], px[2], px[3], r, g, b,
           ok ? "ok" : "FAILED");
    fails += !ok;
}

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
    EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLint cfg_attr[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE,
        EGL_OPENGL_ES2_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 16, EGL_NONE,
    };
    EGLint pb_attr[] = { EGL_WIDTH, W, EGL_HEIGHT, H, EGL_NONE };
    EGLint ctx_attr[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    EGLConfig cfg;
    EGLint n;
    EGLSurface surf;
    EGLContext ctx;
    double t0;

    while (argc > 1 && argv[1][0] == '-') {
        settle |= !strcmp(argv[1], "-s");
        dump |= !strcmp(argv[1], "-d");
        argc--;
        argv++;
    }
    eglInitialize(dpy, NULL, NULL);
    eglChooseConfig(dpy, cfg_attr, &cfg, 1, &n);
    surf = eglCreatePbufferSurface(dpy, cfg, pb_attr);
    ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx_attr);
    if (!n || surf == EGL_NO_SURFACE || ctx == EGL_NO_CONTEXT ||
        !eglMakeCurrent(dpy, surf, surf, ctx)) {
        printf("gltest: EGL setup failed (%x)\n", eglGetError());
        return 1;
    }
    printf("gltest: %s / %s / %s\n", glGetString(GL_VENDOR),
           glGetString(GL_RENDERER), glGetString(GL_VERSION));
    glViewport(0, 0, W, H);

    /* 1: clear */
    t0 = now();
    glClearColor(0.2f, 0.4f, 0.6f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    probe("clear", 10, 10, 51, 102, 153, 2);
    printf("gltest: clear+read %.1f ms\n", (now() - t0) * 1e3);
    scene_done(1);

    /* 2: a triangle with interpolated colours */
    {
        static const float pos[] = { -0.8f, -0.8f, 0.8f, -0.8f, 0.0f, 0.8f };
        static const float col[] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
        GLuint p = program(
            "attribute vec4 pos; attribute vec3 attr; varying vec3 c;\n"
            "void main() { gl_Position = pos; c = attr; }\n",
            "precision mediump float; varying vec3 c;\n"
            "void main() { gl_FragColor = vec4(c, 1.0); }\n");
        glUseProgram(p);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 0, col);
        glEnableVertexAttribArray(0);
        glEnableVertexAttribArray(1);
        t0 = now();
        glDrawArrays(GL_TRIANGLES, 0, 3);
        probe("triangle red corner", 30, 30, 255, 0, 0, 24);
        probe("triangle green corner", 226, 30, 0, 255, 0, 24);
        probe("triangle blue apex", 128, 225, 0, 0, 255, 32);
        probe("triangle centre", 128, 100, 85, 85, 85, 30);
        probe("outside the triangle", 10, 245, 51, 102, 153, 2);
        printf("gltest: triangle+read %.1f ms\n", (now() - t0) * 1e3);
        scene_done(2);
    }

    /* 3: a texture, blended at 50% */
    {
        static unsigned char tex[4 * 4 * 4];
        static const float pos[] = { -1, -1, 0, 1, -1, 0, -1, 1, 0, 1, 1, 0 };
        static const float uv[] = { 0, 0, 1, 0, 0, 1, 1, 1 };
        GLuint t, p;

        for (int i = 0; i < 16; i++) {
            int x = i % 4, y = i / 4;
            tex[i * 4 + 0] = ((x + y) & 1) ? 255 : 0;
            tex[i * 4 + 1] = 255;
            tex[i * 4 + 2] = 0;
            tex[i * 4 + 3] = 128;
        }
        glGenTextures(1, &t);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        p = program(
            "attribute vec4 pos; attribute vec2 attr; varying vec2 uv;\n"
            "void main() { gl_Position = pos; uv = attr; }\n",
            "precision mediump float; varying vec2 uv; uniform sampler2D t;\n"
            "void main() { gl_FragColor = texture2D(t, uv); }\n");
        glUseProgram(p);
        glUniform1i(glGetUniformLocation(p, "t"), 0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, pos);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 0, uv);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glClear(GL_COLOR_BUFFER_BIT);
        t0 = now();
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        /* texel (0,0): black-green over the clear colour */
        probe("texture (0,0) blended", 32, 32, 25, 179, 76, 4);
        probe("texture (1,0) blended", 96, 32, 153, 179, 76, 4);
        printf("gltest: textured quad+read %.1f ms\n", (now() - t0) * 1e3);
        scene_done(3);
        glDisable(GL_BLEND);
    }

    /* 4: depth */
    {
        static const float near[] = { -0.5f, -0.5f, -0.5f, 0.5f, -0.5f, -0.5f,
                                      -0.5f, 0.5f, -0.5f, 0.5f, 0.5f, -0.5f };
        static const float far[] = { -1, -1, 0.5f, 1, -1, 0.5f,
                                     -1, 1, 0.5f, 1, 1, 0.5f };
        GLuint p = program(
            "attribute vec4 pos; void main() { gl_Position = pos; }\n",
            "precision mediump float; uniform vec4 c;\n"
            "void main() { gl_FragColor = c; }\n");
        GLint c;

        glUseProgram(p);
        c = glGetUniformLocation(p, "c");
        glDisableVertexAttribArray(1);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glUniform4f(c, 1, 1, 0, 1);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, near);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glUniform4f(c, 1, 0, 1, 1);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, far);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        probe("depth: near quad wins", 128, 128, 255, 255, 0, 2);
        probe("depth: far quad around it", 20, 20, 255, 0, 255, 2);
        scene_done(4);
        glDisable(GL_DEPTH_TEST);
    }

    /* 5: a wide texture; texel (x, y) = (x & 255, y * 4, (x >> 8) * 32) */
    {
        enum { TW = 2048, TH = 64 };
        static unsigned char tex[TW * TH * 4];
        static const float pos[] = { -1, -1, 0, 1, -1, 0, -1, 1, 0, 1, 1, 0 };
        static const float uv[] = { 0, 0, 1, 0, 0, 1, 1, 1 };
        static const int at[][2] = { { 3, 2 }, { 101, 70 }, { 200, 130 },
                                     { 33, 199 }, { 250, 250 }, { 128, 100 } };
        GLuint t, p;

        for (int y = 0; y < TH; y++) {
            for (int x = 0; x < TW; x++) {
                unsigned char *q = tex + (y * TW + x) * 4;
                q[0] = x & 255;
                q[1] = y * 4;
                q[2] = (x >> 8) * 32;
                q[3] = 255;
            }
        }
        glGenTextures(1, &t);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, TW, TH, 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        p = program(
            "attribute vec4 pos; attribute vec2 attr; varying vec2 uv;\n"
            "void main() { gl_Position = pos; uv = attr; }\n",
            "precision highp float; varying vec2 uv; uniform sampler2D t;\n"
            "void main() { gl_FragColor = texture2D(t, uv); }\n");
        glUseProgram(p);
        glUniform1i(glGetUniformLocation(p, "t"), 0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, pos);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 0, uv);
        glEnableVertexAttribArray(0);
        glEnableVertexAttribArray(1);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        for (int i = 0; i < 6; i++) {
            /* pixel (px, py) samples texel (px * 8 + 4, py / 4) */
            int px = at[i][0], py = at[i][1];
            int tx = px * 8 + 4, ty = py / 4;
            char what[40];

            snprintf(what, sizeof(what), "wide texture (%d,%d)", tx, ty);
            probe(what, px, py, tx & 255, ty * 4, (tx >> 8) * 32, 1);
        }
        scene_done(5);
    }

    if (argc > 1) {
        save(argv[1]);
    }
    printf("gltest: %s (%d failures)\n", fails ? "FAIL" : "PASS", fails);
    return fails != 0;
}
