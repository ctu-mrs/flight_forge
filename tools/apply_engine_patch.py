#!/usr/bin/env python3
# Exports the Nanite id pass's Renderer declarations, keeps Lumen cards around every view, shares radiance caches across share-origin views, reports a hung Vulkan GPU, stops the notification focus loop on Linux. Usage: tools/apply_engine_patch.py <engine root> [--check | --revert]
import json, os, sys

SUPPORTED = (5, 7)
MACRO = "RENDERER_API "
MARKER = os.path.join("Engine", "Build", "FlightForgeEnginePatch.json")
RENDERER = os.path.join("Engine", "Source", "Runtime", "Renderer", "Private")
FEATURES = ["nanite_ids", "lumen_view_origins", "shared_radiance_cache", "vulkan_gpu_timeout", "linux_notification_focus"]
VULKAN_SUBMISSION = os.path.join("..", "..", "VulkanRHI", "Private", "VulkanSubmission.cpp")
LINUX_APPLICATION = os.path.join("..", "..", "ApplicationCore", "Private", "Linux", "LinuxApplication.cpp")

EXPORTS = {
    "Nanite/NaniteCullRaster.h": [
        "FRasterContext InitRasterContext(",
        "\tstatic TUniquePtr< IRenderer > Create(",
        "\tvoid SetViewFlags(const FViewInfo& View);",
    ],
    "Nanite/NaniteShared.h": [
        "FPackedView CreatePackedViewFromViewInfo(",
        "\tstatic FPackedViewArray* Create(FRDGBuilder& GraphBuilder, uint32 NumViews, ArrayType&& Views);",
    ],
    "SceneRendering.h": [
        "\tFViewShaderParameters GetShaderParameters() const;",
    ],
    "ScenePrivate.h": [
        "\tvirtual FPrimitiveSceneInfo* GetPrimitiveSceneInfo(FPrimitiveComponentId PrimitiveId) const final;",
    ],
}


# whole-line replacements: (plain, patched)
REPLACEMENTS = {
    # the shared Lumen scene's card culling takes every origin the plugin hands a family, not just LUMEN_MAX_VIEWS (2) including its own views
    "Lumen/LumenSceneRendering.cpp": [
        ("\t\tif (bAddOrigin && OutOrigins.Num() < LUMEN_MAX_VIEWS)", "\t\tif (bAddOrigin)"),
    ],
    # r.Lumen.RadianceCache.ShareOrigin: the screen probe and translucency volume caches of a share-origin view state are its target's
    "Lumen/LumenScreenProbeGather.cpp": [
        ("\t\t\t\tView.ViewState->Lumen.RadianceCacheState,", "\t\t\t\tView.ViewState->RadianceCacheOwner().RadianceCacheState,"),
        ("\t\t\t\t\t\tView.ViewState->Lumen.TranslucencyVolumeRadianceCacheState,", "\t\t\t\t\t\tView.ViewState->RadianceCacheOwner().TranslucencyVolumeRadianceCacheState,"),
    ],
    "Lumen/LumenIrradianceFieldGather.cpp": [
        ("\t\tView.ViewState->Lumen.RadianceCacheState,", "\t\tView.ViewState->RadianceCacheOwner().RadianceCacheState,"),
        ("\t\t\tView.ViewState->Lumen.TranslucencyVolumeRadianceCacheState,", "\t\t\tView.ViewState->RadianceCacheOwner().TranslucencyVolumeRadianceCacheState,"),
    ],
    "Lumen/LumenTranslucencyVolumeLighting.cpp": [
        ("\t\t\t\t\tView.ViewState->Lumen.TranslucencyVolumeRadianceCacheState,", "\t\t\t\t\tView.ViewState->RadianceCacheOwner().TranslucencyVolumeRadianceCacheState,"),
    ],
}

# multi-line edits: (plain, patched); an insertion keeps its anchor inside the patched text
FRAME_INDEX = "\t\t\t\tPassParameters->FrameNumber = View.ViewState ? View.ViewState->GetFrameIndex() : View.Family->FrameNumber;\n"
SHARED_FRAME_INDEX = "\t\t\t\tPassParameters->FrameNumber = RadianceCacheFrameIndex(View);\n"
RAISE_NOTIFICATIONS_HEAD = "void FLinuxApplication::RaiseNotificationWindows(const TSharedPtr< FLinuxWindow >& ParentWindow)\n{\n"
RAISE_NOTIFICATIONS_LOOP = (
    "\t// Raise notification windows above everything except for modal windows\n"
    "\tfor (int32 WindowIndex=0; WindowIndex < NotificationWindows.Num(); ++WindowIndex)\n\t{\n"
    "\t\tTSharedRef< FLinuxWindow > NotificationWindow = NotificationWindows[WindowIndex];\n\n"
    "\t\tif(!ParentWindow->IsModalWindow())\n\t\t{\n\t\t\tSDL_RaiseWindow(NotificationWindow->GetHWnd());\n\t\t}\n\t}\n")
BLOCKS = {
    "ScenePrivate.h": [
        ("/**\n * The scene manager's private implementation of persistent view state.\n",
         "extern int32 GLumenRadianceCacheShareOrigin;\n\n"
         "/**\n * The scene manager's private implementation of persistent view state.\n"),
        ("\tuint32 ShareOriginUniqueID;\n",
         "\tuint32 ShareOriginUniqueID;\n\n"
         "\tFSceneViewState* ShareOriginState = nullptr;\n"
         "\tbool bShareOriginTarget = false;\n"
         "\tuint32 SharedRadianceCacheFrameIndex = 0;\n"
         "\tuint64 SharedRadianceCacheFrameCounter = 0;\n"),
        ("\tuint32 GetShareOriginViewKey() const\n\t{\n\t\treturn ShareOriginUniqueID;\n\t}\n",
         "\tuint32 GetShareOriginViewKey() const\n\t{\n\t\treturn ShareOriginUniqueID;\n\t}\n\n"
         "\tbool SharesRadianceCache() const\n\t{\n\t\treturn GLumenRadianceCacheShareOrigin != 0 && (ShareOriginState || bShareOriginTarget);\n\t}\n\n"
         "\tFLumenViewState& RadianceCacheOwner()\n\t{\n\t\treturn GLumenRadianceCacheShareOrigin != 0 && ShareOriginState ? ShareOriginState->Lumen : Lumen;\n\t}\n"),
    ],
    "RendererScene.cpp": [
        ("\t\tShareOriginUniqueID = ShareOriginTarget->UniqueID;\n",
         "\t\tShareOriginUniqueID = ShareOriginTarget->UniqueID;\n"
         "\t\tShareOriginState = ShareOriginTarget;\n"
         "\t\tShareOriginTarget->bShareOriginTarget = true;\n"),
    ],
    "Lumen/LumenRadianceCache.cpp": [
        # a group's views render in different families and view states, so they age probes by one clock that ticks in frames the group renders
        ("int32 GRadianceCacheUpdate = 1;\n",
         "int32 GLumenRadianceCacheShareOrigin = 0;\n"
         "FAutoConsoleVariableRef CVarLumenRadianceCacheShareOrigin(\n"
         "\tTEXT(\"r.Lumen.RadianceCache.ShareOrigin\"),\n"
         "\tGLumenRadianceCacheShareOrigin,\n"
         "\tTEXT(\"1: view states sharing an origin (FSceneViewStateReference::ShareOrigin) share their target's radiance caches\"),\n"
         "\tECVF_RenderThreadSafe\n);\n\n"
         "static uint32 RadianceCacheFrameIndex(const FViewInfo& View)\n{\n"
         "\tif (!View.ViewState)\n\t{\n\t\treturn View.Family->FrameNumber;\n\t}\n"
         "\tif (!View.ViewState->SharesRadianceCache())\n\t{\n\t\treturn View.ViewState->GetFrameIndex();\n\t}\n"
         "\tFSceneViewState& Owner = View.ViewState->ShareOriginState ? *View.ViewState->ShareOriginState : *View.ViewState;\n"
         "\tif (Owner.SharedRadianceCacheFrameCounter != GFrameCounterRenderThread)\n\t{\n"
         "\t\tOwner.SharedRadianceCacheFrameCounter = GFrameCounterRenderThread;\n"
         "\t\t++Owner.SharedRadianceCacheFrameIndex;\n\t}\n"
         "\treturn Owner.SharedRadianceCacheFrameIndex;\n}\n\n"
         "int32 GRadianceCacheUpdate = 1;\n"),
        # a group's views stay within a cell of each other, so the clipmaps hold still instead of following whichever view rendered last
        ("\tconst FVector NewViewOrigin = View.ViewMatrices.GetViewOrigin();\n\n"
         "\tCacheState.Clipmaps.SetNum(NumClipmaps);\n\n"
         "\tdouble Level0CellSize = (ClipmapWorldExtent * 2.0f) / ClipmapResolution;\n",
         "\tFVector NewViewOrigin = View.ViewMatrices.GetViewOrigin();\n"
         "\tdouble Level0CellSize = (ClipmapWorldExtent * 2.0f) / ClipmapResolution;\n"
         "\tif (View.ViewState && View.ViewState->SharesRadianceCache() && !bResetState && CacheState.Clipmaps.Num() > 0\n"
         "\t\t&& FVector::Dist(NewViewOrigin, CacheState.Clipmaps[0].Center) < Level0CellSize)\n\t{\n"
         "\t\tNewViewOrigin = CacheState.Clipmaps[0].Center;\n\t}\n\n"
         "\tCacheState.Clipmaps.SetNum(NumClipmaps);\n"),
        # the last update may have been another view's: reproject its probes through world space
        ("\t\t\tSetupOutputs.LastFrameClipmaps = RadianceCacheState.Clipmaps;\n",
         "\t\t\tSetupOutputs.LastFrameClipmaps = RadianceCacheState.Clipmaps;\n"
         "\t\t\tif (View.ViewState && View.ViewState->SharesRadianceCache())\n\t\t\t{\n"
         "\t\t\t\tfor (FRadianceCacheClipmap& Clipmap : SetupOutputs.LastFrameClipmaps)\n\t\t\t\t{\n"
         "\t\t\t\t\tClipmap.CornerTranslatedWorldSpace = (FVector3f)(Clipmap.CornerWorldSpace + View.PrevViewInfo.ViewMatrices.GetPreViewTranslation());\n"
         "\t\t\t\t}\n\t\t\t}\n"),
        ("\t\t\t\t\tPassParameters->FrameNumber = View.ViewState->GetFrameIndex();\n",
         "\t\t\t\t\tPassParameters->FrameNumber = RadianceCacheFrameIndex(View);\n"),
        ("\t\t\t\tPassParameters->DownsampleDistanceFromCameraSq = GLumenRadianceCacheDownsampleDistanceFromCamera * GLumenRadianceCacheDownsampleDistanceFromCamera;\n" + FRAME_INDEX,
         "\t\t\t\tPassParameters->DownsampleDistanceFromCameraSq = GLumenRadianceCacheDownsampleDistanceFromCamera * GLumenRadianceCacheDownsampleDistanceFromCamera;\n" + SHARED_FRAME_INDEX),
        ("\t\t\t\tPassParameters->FirstClipmapWorldExtentRcp = 1.0f / FMath::Max(RadianceCacheInputs.ClipmapWorldExtent, 1.0f);\n" + FRAME_INDEX,
         "\t\t\t\tPassParameters->FirstClipmapWorldExtentRcp = 1.0f / FMath::Max(RadianceCacheInputs.ClipmapWorldExtent, 1.0f);\n" + SHARED_FRAME_INDEX),
    ],
    # r.Vulkan.GPUTimeoutSeconds: a killed channel never returns VK_ERROR_DEVICE_LOST, so without it the interrupt thread waits forever
    VULKAN_SUBMISSION: [
        ("extern CORE_API bool GIsGPUCrashed;\n",
         "extern CORE_API bool GIsGPUCrashed;\n\n"
         "static float GVulkanGPUTimeoutSeconds = 0.0f;\n"
         "static FAutoConsoleVariableRef CVarVulkanGPUTimeoutSeconds(\n"
         "\tTEXT(\"r.Vulkan.GPUTimeoutSeconds\"),\n"
         "\tGVulkanGPUTimeoutSeconds,\n"
         "\tTEXT(\"Seconds the interrupt thread waits on the same unfinished submissions before it reports a GPU crash (breadcrumbs, OnGPUCrash); 0 waits forever\"),\n"
         "\tECVF_Default\n);\n"),
        ("\t\t\t// Some work completed and we made progress, or we stopped waiting because of CPUTimelineSemaphore\n",
         "\t\t\tstatic thread_local FVulkanPayload* WaitedPayloads[NumQueues] = {};\n"
         "\t\t\tstatic thread_local uint64 WaitedValues[NumQueues] = {};\n"
         "\t\t\tstatic thread_local uint32 NumWaited = 0;\n"
         "\t\t\tstatic thread_local double WaitStart = 0.0;\n"
         "\t\t\tbool bSameWait = !bProgress && NumWaited == NumSyncs;\n"
         "\t\t\tfor (uint32 Index = 0; Index < NumSyncs; ++Index)\n\t\t\t{\n"
         "\t\t\t\tbSameWait &= WaitedPayloads[Index] == NextPayloads[Index] && WaitedValues[Index] == NextPayloads[Index]->TimelineSemaphoreValue;\n"
         "\t\t\t\tWaitedPayloads[Index] = NextPayloads[Index];\n"
         "\t\t\t\tWaitedValues[Index] = NextPayloads[Index]->TimelineSemaphoreValue;\n\t\t\t}\n"
         "\t\t\tNumWaited = NumSyncs;\n"
         "\t\t\tconst double Now = FPlatformTime::Seconds();\n"
         "\t\t\tif (!bSameWait)\n\t\t\t{\n\t\t\t\tWaitStart = Now;\n\t\t\t}\n"
         "\t\t\telse if (GVulkanGPUTimeoutSeconds > 0.0f && Now - WaitStart > GVulkanGPUTimeoutSeconds && !GIsGPUCrashed)\n\t\t\t{\n"
         "\t\t\t\tUE_LOG(LogVulkanRHI, Error, TEXT(\"The GPU has not finished a submission for %.1f s (r.Vulkan.GPUTimeoutSeconds): treating it as lost\"), Now - WaitStart);\n"
         "\t\t\t\tGIsGPUCrashed = true;\n"
         "\t\t\t\tTerminateOnGPUCrash(TEXT(\"r.Vulkan.GPUTimeoutSeconds\"));\n\t\t\t}\n\n"
         "\t\t\t// Some work completed and we made progress, or we stopped waiting because of CPUTimelineSemaphore\n"),
    ],
    # i3 focuses a raised window: with two notifications every focus event raised both again, doubling the events until Xorg and the editor stalled for minutes
    LINUX_APPLICATION: [
        ("\t\t\tCurrentFocusWindow = CurrentEventWindow;\n\n"
         "\t\t\tif (NotificationWindows.Num() > 0)\n\t\t\t{\n\t\t\t\tRaiseNotificationWindows(CurrentEventWindow);\n\t\t\t}\n",
         "\t\t\tCurrentFocusWindow = CurrentEventWindow;\n\n"
         "\t\t\t// Don't raise the notification windows here. Window managers such as i3 give focus to a raised window, so\n"
         "\t\t\t// every notification would gain focus and raise all the others again, flooding the X server with events.\n"),
        (RAISE_NOTIFICATIONS_HEAD + RAISE_NOTIFICATIONS_LOOP + "}\n",
         RAISE_NOTIFICATIONS_HEAD
         + "\t// Only change the stacking order, notifications must not request activation\n"
         "\tconst bool bActivate = SDL_GetHintBoolean(SDL_HINT_WINDOW_ACTIVATE_WHEN_RAISED, true);\n"
         "\tSDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_RAISED, \"0\");\n\n"
         + RAISE_NOTIFICATIONS_LOOP
         + "\n\tSDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_RAISED, bActivate ? \"1\" : \"0\");\n}\n"),
    ],
}


def exported(line):
    body = line.lstrip("\t")
    return line[: len(line) - len(body)] + MACRO + body


def fail(message):
    sys.exit(f"apply_engine_patch: {message}")


args = [a for a in sys.argv[1:] if not a.startswith("--")]
flags = {a for a in sys.argv[1:] if a.startswith("--")}
if len(args) != 1 or flags - {"--check", "--revert"} or len(flags) > 1:
    fail("usage: apply_engine_patch.py <engine root> [--check | --revert]")

root = args[0]
try:
    version = json.load(open(os.path.join(root, "Engine", "Build", "Build.version")))
except OSError:
    fail(f"{root} is not an engine root")
if os.path.exists(os.path.join(root, "Engine", "Build", "InstalledBuild.txt")):
    fail("an installed engine cannot be rebuilt, use a source checkout")
if (version["MajorVersion"], version["MinorVersion"]) != SUPPORTED:
    fail(f"written for {SUPPORTED[0]}.{SUPPORTED[1]}, this engine is {version['MajorVersion']}.{version['MinorVersion']}")

revert = "--revert" in flags
edits = {}
for header, lines in EXPORTS.items():
    edits.setdefault(header, []).extend((f"\n{line}\n", f"\n{exported(line)}\n") for line in lines)
for source_file, pairs in REPLACEMENTS.items():
    edits.setdefault(source_file, []).extend((f"\n{plain}\n", f"\n{patched}\n") for plain, patched in pairs)
for source_file, pairs in BLOCKS.items():
    edits.setdefault(source_file, []).extend(pairs)
total = sum(len(pairs) for pairs in edits.values())

plan, missing = {}, 0
for name, pairs in edits.items():
    path = os.path.join(root, RENDERER, name)
    text = open(path, newline="").read()
    for plain, patched in pairs:
        done = text.count(patched)
        if done > 1 or (done == 0 and text.count(plain) != 1):
            fail(f"{name}: expected one '{plain.strip().splitlines()[0]}', found {text.count(plain)} plain and {done} patched")
        if (done == 0) != revert:
            missing += 1
            text = text.replace(patched, plain) if revert else text.replace(plain, patched)
    plan[path] = text

if "--check" in flags:
    print(f"{total - missing}/{total} edits applied")
    sys.exit(1 if missing else 0)

for path, text in plan.items():
    if text != open(path, newline="").read():
        open(path, "w", newline="").write(text)

marker = os.path.join(root, MARKER)
if revert:
    if os.path.exists(marker):
        os.remove(marker)
else:
    json.dump({"features": FEATURES, "exports": sum(len(lines) for lines in EXPORTS.values()), "replacements": sum(len(p) for p in REPLACEMENTS.values()),
               "blocks": sum(len(p) for p in BLOCKS.values())}, open(marker, "w"))
print(f"{'reverted' if revert else 'applied'} {missing} edit(s), {'removed' if revert else 'wrote'} {MARKER}")
