package org.ut3.port;

import java.io.File;
import org.ut3.port.launcher.TextureBackend;

/** Optional launcher job; the game always retains its ordinary DXT loader.
 *
 *  Not selective (TextureBackend.selective() stays false; checked on 25 November 2026): the readers do fall back per
 *  texture (host/d3d9_resource.c looks every DXT texture up in the cache; Vulkan keeps the original blocks of each
 *  BC format the driver samples, d3d_vk_original_texture), but the OpenGL ES renderer has no S3TC storage at all
 *  (host/d3d9_format.c): a texture missing from the cache is decoded to RGBA8 on the CPU even where the driver
 *  samples that DXT format. A conversion limited to the formats the launcher's GLES probe calls missing (PowerVR:
 *  DXT5 only) would leave the DXT1 textures on the CPU decode, worse than converting all; elsewhere UT3's data
 *  (DXT1 and DXT5 only) and the measured drivers (all BC formats or none) make it convert everything anyway. The
 *  converter (android/texconv/ut3tex.cpp) also writes a new cache file each time and cannot extend one. */
public final class TextureConverter implements TextureBackend {
    static { System.loadLibrary("texconv"); }
    private static native long[] nativeScan(String game);
    private static native int nativeConvert(String game,int format,int threads,String index,int archiveFd);
    private static native int nativeUndo(String game);
    private static native void nativeCancel();
    private static native long[] nativeProgress();
    private static native String nativeMessage();
    @Override public Scan scan(File game) {
        return scan(game,null,-1);
    }
    @Override public Scan scan(File game,File index,int archiveFd) {
        Scan out=new Scan();out.estimated=true;long[] values=nativeScan(game.getAbsolutePath());
        if(values==null||values.length!=5){out.failure=nativeMessage();return out;}
        out.textures=values[0];out.bytes=values[1];out.converted=(int)values[2];out.convertedTextures=values[3];out.convertedBytes=values[4];
        return out;
    }
    @Override public int convert(File game,int format,int threads) { return convert(game,format,threads,null,-1); }
    @Override public int convert(File game,int format,int threads,File index,int archiveFd) {
        return nativeConvert(game.getAbsolutePath(),format,threads,index==null?null:index.getAbsolutePath(),archiveFd);
    }
    @Override public int undo(File game) { return nativeUndo(game.getAbsolutePath()); }
    @Override public void cancel() { nativeCancel(); }
    @Override public long[] progress() { return nativeProgress(); }
    @Override public String message() { return nativeMessage(); }
}
