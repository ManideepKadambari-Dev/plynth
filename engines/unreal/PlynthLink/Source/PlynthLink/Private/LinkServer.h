#pragma once

#include "CoreMinimal.h"
#include "Containers/Queue.h"
#include "Containers/Ticker.h"
#include "HAL/Runnable.h"

#include <atomic>

class FSocket;
class FRunnableThread;
struct FPythonRun;

// The connection Plynth sends through (issue 337). While the editor runs, it listens on 127.0.0.1 only, on the first
// free port from 6790 to 6809, and writes the port and a random token of this session to
// <Project>/Saved/PlynthLink/link.json. Each request is one JSON line that carries the token: a ping, answered with the
// plugin's versions, or a Python command, which runs on the game thread through Unreal's Python plugin while its output
// lines stream back, then its result. The command runs from the editor's core ticker, between frames, the way Unreal's
// own remote execution runs it: run inside a game thread task, an import that waits for game thread work would stop the
// editor. One command runs at a time; any other gets "busy". Other peers and wrong tokens are refused.
class FPlynthLinkServer : public FRunnable
{
public:
	// Opens the port and writes link.json. False when no port of the range could be opened.
	bool Start();
	// Stops listening, waits for open connections to end and deletes link.json.
	void Shutdown();

	virtual uint32 Run() override;

private:
	void Serve(FSocket* Client);
	void Answer(FSocket* Client, const FString& Line);
	void RunPython(FSocket* Client, const FString& Mode, const FString& Command);
	bool Tick(float DeltaTime);
	void WriteLinkFile() const;
	FString LinkFilePath() const;

	FSocket* Listener = nullptr;
	FRunnableThread* Thread = nullptr;
	int32 Port = 0;
	FString Token;
	std::atomic<bool> bStopping{false};
	std::atomic<bool> bBusy{false};
	std::atomic<int32> OpenConnections{0};
	TQueue<TSharedPtr<FPythonRun, ESPMode::ThreadSafe>, EQueueMode::Mpsc> Pending;
	FTSTicker::FDelegateHandle TickHandle;
};
