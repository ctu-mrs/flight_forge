#pragma once

#include "CoreMinimal.h"

class UWorld;

// ModelForgeSplatScene's scene loader by reflection, so FlightForge builds without the plugin
namespace ModelForgeScene
{

// the export folder a loader in the world is loading or showing; empty when there is none or it failed
FString ActiveFolder(UWorld* World);

bool Load(UWorld* World, const FString& Folder);

// the ground point of the export's player start, once the loader has put the player there
bool PlacedStart(UWorld* World, FVector& OutGround);

// a loader's export folder (empty: none loading or shown) and whether its scene is ready for robots: the splat
// settled, every collision tile cooked and, when the export has a player start, the player put there. Game thread.
FString SceneState(UWorld* World, bool& bOutReady);

}  // namespace ModelForgeScene
