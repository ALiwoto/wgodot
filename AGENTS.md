# wgodot AGENTS guide

Rules:

- **NEVER EVER EVER** use Godot's GDExtension mechanism or propose it as a solution. Its reliance on Godot's reflection system conflicts with WGodot's design goals (and gd2cpp). Native integration must preserve strict typing and avoid reflection-based dispatch and string lookups **as much as possible**.

1. Do changes in a way that they create the least possible conflicts with official Godot, we usually do this by creating entirely new file for our changes, and only do the hook parts from the official godot files.

2. To make sure our changes survive during upstream pull, add this comment to our changes:

```cpp
// wgodot-changes::begin

...our changes here...

// wgodot-changes::end
```

in case the entire file is for us, add this at the beginning of the file:

```cpp
// wgodot-changes::file
```

3. To build the engine on windows, you can use `build_wgodot.ps1`; it has proper default args.

4. For project settings registered with `GLOBAL_DEF`, use `GLOBAL_GET` / `GLOBAL_GET_CACHED` directly at the call site unless there is a clear reuse or compatibility reason. Do not add one-off helper functions or `has_setting` fallbacks for a single setting.

5. DO NOT TOUCH GIT. Git is for humans. You are allowed to do read-only git operations, but DO NOT do things that will modify the repo. e.g. do NOT unstage changes. Changes are staged when they are reviewed, etc.

6. DO NOT CHANGE THE PLAN MID-WAY. When we've talked about a specific plan beforehand and you are editing files, and then you research about something and find out that that thing is not possible, DO NOT CHANGE THE PLANS and make entirely different edits. First STOP and ask the user about whether this plan is ok or not, and explain why the previous agreed-upon plan cannot be done and discuss it properly with the user BEFORE doing any new plans.


7. The main goals for GitHub workflows:
  - make sure the build time is reduced because of caches
  - don't hammer github's infrastructure with thousands of repeated caches

8. DO NOT hardcode names into cpp emitter, that's gonna get it bloated, and then tomorrow if godot changes their methods names we will have to constantly rework our cpp emitter. if you CANNOT do something WITHOUT hardcoding the name in the cpp emitter, then stop it and tell me, we will find some solution.

9. when writing code that touches multi-threading (or other code-paths are touching this code-path through multi-threading), be extremely extremely cautious about thread-safety, try to find possible race conditions in the code you just wrote and fix them properly, in a way that also doesn't hurt performance (e.g. we have lots of parallel works for speeding up things such as resource loading etc).
