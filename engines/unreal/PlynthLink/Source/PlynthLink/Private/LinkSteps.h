#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformTime.h"

// Collects the time of each step of one send, in milliseconds, in the order the steps ran.
struct FLinkSteps
{
	TArray<TPair<FString, int32>> Entries;

	void Add(const FString& Step, int32 Ms)
	{
		for (TPair<FString, int32>& Entry : Entries)
		{
			if (Entry.Key == Step)
			{
				Entry.Value += Ms;
				return;
			}
		}
		Entries.Emplace(Step, Ms);
	}
};

// Adds the time between its creation and its end to a step.
class FLinkStepTimer
{
public:
	FLinkStepTimer(FLinkSteps& InSteps, const TCHAR* InStep) : Steps(InSteps), Step(InStep), Start(FPlatformTime::Seconds()) {}
	~FLinkStepTimer() { Steps.Add(Step, ElapsedMs()); }

	int32 ElapsedMs() const { return static_cast<int32>((FPlatformTime::Seconds() - Start) * 1000.0); }

private:
	FLinkSteps& Steps;
	FString Step;
	double Start;
};
