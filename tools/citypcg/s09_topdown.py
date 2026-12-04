"""orthographic top-down of the city (fog off) for the Atlas comparison: SceneCapture2D -> PNG.
Image as captured: top = +X, right = +Y. compare_atlas.py rotates it to the map frame (+X left, +Y up).
CITYPCG_TD=cx,cy,width_m,px (default 310,290,2400,2048)"""
import os
import unreal
from cpcommon import *  # noqa
cx, cy, wm, px = [float(v) for v in os.environ.get("CITYPCG_TD", "310,290,2400,2048").split(",")]
w = world()
rt = unreal.RenderingLibrary.create_render_target2d(w, int(px), int(px), unreal.TextureRenderTargetFormat.RTF_RGBA8)
cap = actors.spawn_actor_from_class(unreal.SceneCapture2D, unreal.Vector(cx * 100, cy * 100, 300000), unreal.Rotator(0, -90, 0))
c = cap.capture_component2d
c.set_editor_property("projection_type", unreal.CameraProjectionMode.ORTHOGRAPHIC)
c.set_editor_property("ortho_width", wm * 100)
c.set_editor_property("texture_target", rt)
c.set_editor_property("capture_source", unreal.SceneCaptureSource.SCS_FINAL_COLOR_LDR)
flags = []
for f in ("Fog", "VolumetricFog", "AtmosphericFog", "Cloud", "DynamicShadows"):
    s = unreal.EngineShowFlagsSetting(); s.set_editor_property("show_flag_name", f); s.set_editor_property("enabled", f == "DynamicShadows"); flags.append(s)
c.set_editor_property("show_flag_settings", flags)
c.capture_scene()
d = os.path.join(OUT, "tmp")
unreal.RenderingLibrary.export_render_target(w, rt, d, "topdown.png")
actors.destroy_actor(cap)
print("topdown", os.path.join(d, "topdown.png"), cx, cy, wm, px)
