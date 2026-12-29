package lab.magiccalendar;

import android.graphics.*;
import java.util.Arrays;

/** Cache immutable effect snapshots; changed optical uniforms still create a fresh snapshot. */
final class GlassEffectState {
    private final float[] values = new float[30], applied = new float[30];
    private RenderEffect effect, blur;
    private float blurRadius;
    private boolean valid;

    boolean update(RuntimeShader program, RectF face, RectF lens, float lift, float radius,
                   boolean pane, float pass, int tint, float opacity, float progress,
                   boolean material, Rect capture, int margin, float frostedRadius, MagicUi ui) {
        float[] v = values;
        v[0]=face.centerX(); v[1]=face.centerY(); v[2]=face.width()/2; v[3]=face.height()/2;
        v[4]=radius; v[5]=pane?1:0; v[6]=1; v[7]=margin;
        v[8]=ui.a.getResources().getDisplayMetrics().density;
        v[9]=lens.centerX(); v[10]=lens.centerY(); v[11]=lens.width()/2; v[12]=lens.height()/2;
        v[13]=lift; v[14]=ui.dark?1:0; v[15]=pass; v[16]=material?1:0;
        v[17]=opacity; v[18]=progress;
        v[19]=Color.red(tint)/255f; v[20]=Color.green(tint)/255f;
        v[21]=Color.blue(tint)/255f; v[22]=Color.alpha(tint)/255f;
        v[23]=-capture.left; v[24]=-capture.top;
        v[25]=capture.width(); v[26]=capture.height();
        v[27]=-capture.left-margin; v[28]=-capture.top-margin; v[29]=frostedRadius;
        if (valid && Arrays.equals(values, applied)) return false;
        program.setFloatUniform("bar",v[0],v[1],v[2],v[3]);
        program.setFloatUniform("corner",v[4]); program.setFloatUniform("pane",v[5]);
        program.setFloatUniform("captureScale",v[6]); program.setFloatUniform("margin",v[7]);
        program.setFloatUniform("density",v[8]);
        program.setFloatUniform("lens",v[9],v[10],v[11],v[12]);
        program.setFloatUniform("lift",v[13]); program.setFloatUniform("night",v[14]);
        program.setFloatUniform("passMode",v[15]); program.setFloatUniform("materialOn",v[16]);
        program.setFloatUniform("materialOpacity",v[17]); program.setFloatUniform("materialLift",v[18]);
        program.setFloatUniform("materialTint",v[19],v[20],v[21],v[22]);
        program.setFloatUniform("origin",v[23],v[24]); program.setFloatUniform("sourceSize",v[25],v[26]);
        program.setFloatUniform("sourceOffset",v[27],v[28]);
        // RenderEffect snapshots the builder; reusing one after changing uniforms would freeze motion.
        effect = RenderEffect.createRuntimeShaderEffect(program, "backdrop");
        if (frostedRadius > 0) {
            if (blur == null || blurRadius != frostedRadius) {
                blurRadius = frostedRadius;
                blur = RenderEffect.createBlurEffect(frostedRadius, frostedRadius, Shader.TileMode.CLAMP);
            }
            effect = RenderEffect.createChainEffect(effect, blur);
        }
        System.arraycopy(values,0,applied,0,values.length);
        valid=true;
        return true;
    }

    RenderEffect effect() { return effect; }
    void release() { effect=null; blur=null; valid=false; }
}
