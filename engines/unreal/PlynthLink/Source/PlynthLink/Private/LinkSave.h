#pragma once

#include "CoreMinimal.h"

class UPackage;

// Saves the changed ones of these packages and returns true when all of them are on disk. New mesh and texture files are put
// together in memory and written in the background, which spares Unreal thousands of tiny writes for each file; every other
// package goes through Unreal's own save.
bool SaveLinkPackages(const TArray<UPackage*>& Packages);
