# wgodot-changes::file


def can_build(env, platform):
    # The editor's wgodot module already provides these classes.
    return not env.editor_build


def configure(env):
    pass
