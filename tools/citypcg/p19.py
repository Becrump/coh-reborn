import unreal
print([x for x in dir(unreal) if "TimeUnit" in x or "KeyInterp" in x])
s = unreal.MovieSceneScriptingFloatChannel if hasattr(unreal, "MovieSceneScriptingFloatChannel") else None
print(s, s and [m for m in dir(s) if "key" in m.lower()])
print(s and s.add_key.__doc__[:600])
