def can_build(env, platform):
    return True


# wgodot-changes::begin
def get_opts(platform):
    from SCons.Variables import BoolVariable

    return [BoolVariable("enet_diagnostics", "Collect extended ENet diagnostic counters", False)]


# wgodot-changes::end
def configure(env):
    # wgodot-changes::begin
    # Public ENet classes are also included by native game modules.
    if env["builtin_enet"]:
        env.AppendUnique(wgodot_public_includes=["#thirdparty/enet/"])
    # wgodot-changes::end


def get_doc_classes():
    return [
        "ENetMultiplayerPeer",
        "ENetConnection",
        # wgodot-changes::begin
        "ENetConnectionEvent",
        # wgodot-changes::end
        "ENetPacketPeer",
    ]


def get_doc_path():
    return "doc_classes"
