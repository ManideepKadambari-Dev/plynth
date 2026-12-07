# True when the project has virtual texture support on (r.VirtualTextures). The detection is written by the stream
# that owns the engine settings; until then every texture streams normally.
def enabled():
    return False
