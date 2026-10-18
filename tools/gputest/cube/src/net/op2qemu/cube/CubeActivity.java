/*
 * A spinning, lit cube in a GLSurfaceView (GLES 2): perspective projection,
 * depth test, per-face colours with diffuse lighting from a moving light,
 * and the frame rate in logcat (tag "cube") and on the title.
 */
package net.op2qemu.cube;

import android.app.Activity;
import android.opengl.GLES20;
import android.opengl.GLSurfaceView;
import android.opengl.Matrix;
import android.os.Bundle;
import android.os.SystemClock;
import android.util.Log;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.FloatBuffer;

import javax.microedition.khronos.egl.EGLConfig;
import javax.microedition.khronos.opengles.GL10;

public class CubeActivity extends Activity {
    private GLSurfaceView view;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        view = new GLSurfaceView(this);
        view.setEGLContextClientVersion(2);
        view.setEGLConfigChooser(8, 8, 8, 8, 16, 0);
        view.setRenderer(new CubeRenderer());
        setContentView(view);
    }

    @Override
    protected void onPause() {
        super.onPause();
        view.onPause();
    }

    @Override
    protected void onResume() {
        super.onResume();
        view.onResume();
    }

    private static class CubeRenderer implements GLSurfaceView.Renderer {
        private static final String VS =
            "uniform mat4 mvp; uniform mat4 model;\n" +
            "attribute vec3 pos; attribute vec3 normal; attribute vec3 color;\n" +
            "varying vec3 v_color; varying vec3 v_normal;\n" +
            "void main() {\n" +
            "  gl_Position = mvp * vec4(pos, 1.0);\n" +
            "  v_normal = mat3(model) * normal;\n" +
            "  v_color = color;\n" +
            "}\n";
        private static final String FS =
            "precision mediump float;\n" +
            "uniform vec3 light;\n" +
            "varying vec3 v_color; varying vec3 v_normal;\n" +
            "void main() {\n" +
            "  float d = max(dot(normalize(v_normal), normalize(light)), 0.0);\n" +
            "  gl_FragColor = vec4(v_color * (0.25 + 0.75 * d), 1.0);\n" +
            "}\n";

        /* six faces: normal, colour; two triangles each */
        private static final float[][] FACES = {
            { 0, 0, 1, 0.9f, 0.2f, 0.2f }, { 0, 0, -1, 0.2f, 0.9f, 0.2f },
            { 1, 0, 0, 0.2f, 0.3f, 0.9f }, { -1, 0, 0, 0.9f, 0.9f, 0.2f },
            { 0, 1, 0, 0.9f, 0.4f, 0.9f }, { 0, -1, 0, 0.2f, 0.9f, 0.9f },
        };

        private FloatBuffer verts;
        private int prog, aPos, aNormal, aColor, uMvp, uModel, uLight;
        private final float[] proj = new float[16], viewM = new float[16];
        private final float[] model = new float[16], mvp = new float[16];
        private final float[] tmp = new float[16];
        private long t0 = SystemClock.uptimeMillis(), fpsT = t0;
        private int frames;

        private static int shader(int type, String src) {
            int s = GLES20.glCreateShader(type);
            GLES20.glShaderSource(s, src);
            GLES20.glCompileShader(s);
            return s;
        }

        /* the face's corners from its normal: two axes across it */
        private static void face(float[] f, float[] out, int o) {
            float nx = f[0], ny = f[1], nz = f[2];
            float[] u = Math.abs(ny) > 0.5f ? new float[] { 1, 0, 0 }
                                            : new float[] { 0, 1, 0 };
            float[] v = { ny * u[2] - nz * u[1], nz * u[0] - nx * u[2],
                          nx * u[1] - ny * u[0] };
            int[][] c = { { -1, -1 }, { 1, -1 }, { 1, 1 },
                          { -1, -1 }, { 1, 1 }, { -1, 1 } };
            for (int i = 0; i < 6; i++) {
                for (int k = 0; k < 3; k++) {
                    float n = k == 0 ? nx : k == 1 ? ny : nz;
                    out[o + i * 9 + k] = n + c[i][0] * u[k] + c[i][1] * v[k];
                    out[o + i * 9 + 3 + k] = n;
                    out[o + i * 9 + 6 + k] = f[3 + k];
                }
            }
        }

        @Override
        public void onSurfaceCreated(GL10 unused, EGLConfig config) {
            float[] data = new float[6 * 6 * 9];
            for (int i = 0; i < 6; i++) {
                face(FACES[i], data, i * 54);
            }
            verts = ByteBuffer.allocateDirect(data.length * 4)
                .order(ByteOrder.nativeOrder()).asFloatBuffer();
            verts.put(data).position(0);
            prog = GLES20.glCreateProgram();
            GLES20.glAttachShader(prog, shader(GLES20.GL_VERTEX_SHADER, VS));
            GLES20.glAttachShader(prog, shader(GLES20.GL_FRAGMENT_SHADER, FS));
            GLES20.glLinkProgram(prog);
            aPos = GLES20.glGetAttribLocation(prog, "pos");
            aNormal = GLES20.glGetAttribLocation(prog, "normal");
            aColor = GLES20.glGetAttribLocation(prog, "color");
            uMvp = GLES20.glGetUniformLocation(prog, "mvp");
            uModel = GLES20.glGetUniformLocation(prog, "model");
            uLight = GLES20.glGetUniformLocation(prog, "light");
            GLES20.glEnable(GLES20.GL_DEPTH_TEST);
            GLES20.glEnable(GLES20.GL_CULL_FACE);
            GLES20.glClearColor(0.08f, 0.09f, 0.12f, 1);
            Log.i("cube", "renderer: " + GLES20.glGetString(GLES20.GL_RENDERER));
        }

        @Override
        public void onSurfaceChanged(GL10 unused, int w, int h) {
            GLES20.glViewport(0, 0, w, h);
            Matrix.perspectiveM(proj, 0, 45, (float) w / h, 1, 20);
            Matrix.setLookAtM(viewM, 0, 0, 0, 7, 0, 0, 0, 0, 1, 0);
        }

        @Override
        public void onDrawFrame(GL10 unused) {
            long now = SystemClock.uptimeMillis();
            float t = (now - t0) / 1000f;

            GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT |
                           GLES20.GL_DEPTH_BUFFER_BIT);
            Matrix.setRotateM(model, 0, t * 40, 1, 0.8f, 0.3f);
            Matrix.multiplyMM(tmp, 0, viewM, 0, model, 0);
            Matrix.multiplyMM(mvp, 0, proj, 0, tmp, 0);
            GLES20.glUseProgram(prog);
            GLES20.glUniformMatrix4fv(uMvp, 1, false, mvp, 0);
            GLES20.glUniformMatrix4fv(uModel, 1, false, model, 0);
            GLES20.glUniform3f(uLight, (float) Math.cos(t), 1.0f,
                               1.5f + (float) Math.sin(t));
            verts.position(0);
            GLES20.glVertexAttribPointer(aPos, 3, GLES20.GL_FLOAT, false, 36,
                                         verts);
            verts.position(3);
            GLES20.glVertexAttribPointer(aNormal, 3, GLES20.GL_FLOAT, false,
                                         36, verts);
            verts.position(6);
            GLES20.glVertexAttribPointer(aColor, 3, GLES20.GL_FLOAT, false,
                                         36, verts);
            GLES20.glEnableVertexAttribArray(aPos);
            GLES20.glEnableVertexAttribArray(aNormal);
            GLES20.glEnableVertexAttribArray(aColor);
            GLES20.glDrawArrays(GLES20.GL_TRIANGLES, 0, 36);
            frames++;
            if (now - fpsT >= 5000) {
                Log.i("cube", String.format("%.1f fps",
                                            frames * 1000f / (now - fpsT)));
                frames = 0;
                fpsT = now;
            }
        }
    }
}
