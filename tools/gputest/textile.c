/*
 * textile: find how the Adreno blob lays out a texture in GPU memory.
 * Uploads a texture whose texels encode their coordinates (RGBA8888: x & 0xff,
 * y & 0xff, (x >> 8) | (y >> 8) << 4, 0xa5), draws a quad with
 * it (so the GPU loads its descriptor), then waits so the texture can be
 * dumped from the GPU's side (qom-set /machine/gpu dump "VA LEN FILE").
 *
 * Build (NDK r27, API 23):
 *   aarch64-linux-android23-clang -O2 -o textile textile.c -lEGL -lGLESv2
 * Run: textile [width height [format [seconds]]]   format: rgba (the
 * default), la (GL_LUMINANCE_ALPHA, x and y), l (GL_LUMINANCE, x + 3y),
 * lm (GL_LUMINANCE, a byte per macrotile-sized area: x / 128 and y / 16),
 * h (RGBA half float: the 16-bit x and y as raw bits), f (RGBA float, x
 * and y as raw bits), etc1 (ETC1 blocks
 * holding their block x and y in the first two bytes)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>

static GLuint shader(GLenum type, const char *src)
{
    GLuint s = glCreateShader(type);

    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    return s;
}

int main(int argc, char **argv)
{
    int w = argc > 2 ? atoi(argv[1]) : 256;
    int h = argc > 2 ? atoi(argv[2]) : 256;
    const char *fmt = argc > 3 ? argv[3] : "rgba";
    int wait = argc > 4 ? atoi(argv[4]) : 30;
    int lm = !strcmp(fmt, "lm");
    GLenum glfmt = !strcmp(fmt, "la") ? GL_LUMINANCE_ALPHA :
                   !strcmp(fmt, "l") || lm ? GL_LUMINANCE : GL_RGBA;
    int half = !strcmp(fmt, "h"), etc1 = !strcmp(fmt, "etc1");
    int fl = !strcmp(fmt, "f");
    int cpp = fl ? 16 : half ? 8 : glfmt == GL_RGBA ? 4 :
              glfmt == GL_LUMINANCE_ALPHA ? 2 : 1;
    EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLint cfg_attr[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE,
        EGL_OPENGL_ES2_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE,
    };
    EGLint pb_attr[] = { EGL_WIDTH, 64, EGL_HEIGHT, 64, EGL_NONE };
    EGLint ctx_attr[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    static const float pos[] = { -1, -1, 1, -1, -1, 1, 1, 1 };
    unsigned char *tex;
    EGLConfig cfg;
    EGLint n;
    GLuint t, p;

    eglInitialize(dpy, NULL, NULL);
    eglChooseConfig(dpy, cfg_attr, &cfg, 1, &n);
    EGLSurface surf = eglCreatePbufferSurface(dpy, cfg, pb_attr);
    EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx_attr);
    eglMakeCurrent(dpy, surf, surf, ctx);

    tex = malloc(w * h * 16);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            unsigned char *q = tex + (y * w + x) * cpp;
            if (fl) {
                unsigned int *fq = (unsigned int *)q;
                fq[0] = x;
                fq[1] = y;
                fq[2] = 0;
                fq[3] = 0x3f800000;
            } else if (half) {
                unsigned short *hq = (unsigned short *)q;
                hq[0] = x;
                hq[1] = y;
                hq[2] = 0;
                hq[3] = 0x3c00;
            } else if (cpp == 4) {
                q[0] = x;
                q[1] = y;
                q[2] = (x >> 8) | (y >> 8) << 4;
                q[3] = 0xa5;
            } else if (cpp == 2) {
                q[0] = x;
                q[1] = y;
            } else if (lm) {
                q[0] = (x >> 7) * 16 + (y >> 4) * 3 + (x & 1);
            } else {
                q[0] = x + 3 * y;
            }
        }
    }
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    if (etc1) {
        for (int i = 0; i < (w / 4) * (h / 4); i++) {
            unsigned char *q = tex + i * 8;
            q[0] = i % (w / 4);
            q[1] = i / (w / 4);
            memset(q + 2, 0x5a, 6);
        }
        glCompressedTexImage2D(GL_TEXTURE_2D, 0, 0x8d64 /* ETC1 */, w, h, 0,
                               (w / 4) * (h / 4) * 8, tex);
    } else {
        glTexImage2D(GL_TEXTURE_2D, 0, glfmt, w, h, 0, glfmt,
                     fl ? GL_FLOAT : half ? 0x8d61 /* HALF_FLOAT_OES */ :
                     GL_UNSIGNED_BYTE,
                     tex);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    p = glCreateProgram();
    glAttachShader(p, shader(GL_VERTEX_SHADER,
        "attribute vec4 pos; varying vec2 uv;\n"
        "void main() { gl_Position = pos; uv = pos.xy * 0.5 + 0.5; }\n"));
    glAttachShader(p, shader(GL_FRAGMENT_SHADER,
        "precision mediump float; varying vec2 uv; uniform sampler2D t;\n"
        "void main() { gl_FragColor = texture2D(t, uv); }\n"));
    glBindAttribLocation(p, 0, "pos");
    glLinkProgram(p);
    glUseProgram(p);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
    glEnableVertexAttribArray(0);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glFinish();
    printf("textile: %dx%d %s texture drawn, waiting %d s\n", w, h, fmt,
           wait);
    fflush(stdout);
    sleep(wait);
    return 0;
}
