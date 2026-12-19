#include "LinkServer.h"

#include "PlynthLinkLibrary.h"

#include "Async/Async.h"
#include "Containers/Queue.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/RunnableThread.h"
#include "IPythonScriptPlugin.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/App.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/OutputDevice.h"
#include "Misc/Paths.h"
#include "PythonScriptTypes.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

namespace
{
	constexpr int32 FirstPort = 6790;
	constexpr int32 PortCount = 20;
	constexpr int32 MaxLineBytes = 4 * 1024 * 1024;
	constexpr uint32 Loopback = 0x7F000001;
	const FName PythonCategory(TEXT("LogPython"));
}

// One Python command and what it produced, shared by the ticker that runs it and the connection that streams it.
struct FPythonRun : public FOutputDevice
{
	FString Mode;
	FString Command;
	TQueue<TPair<FString, FString>, EQueueMode::Mpsc> Lines;
	std::atomic<bool> bDone{false};
	bool bSuccess = false;
	FString Result;

	// Keeps each line Python writes, with its level, for the connection to send on.
	virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		if (Category != PythonCategory)
		{
			return;
		}
		const ELogVerbosity::Type Level = static_cast<ELogVerbosity::Type>(Verbosity & ELogVerbosity::VerbosityMask);
		const TCHAR* Name = Level <= ELogVerbosity::Error ? TEXT("Error") : Level == ELogVerbosity::Warning ? TEXT("Warning") : TEXT("Info");
		Lines.Enqueue(TPair<FString, FString>(Name, V));
	}

	virtual bool CanBeUsedOnAnyThread() const override { return true; }
	virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
};

namespace
{
	// One JSON object as one line of text.
	FString LineOf(const TSharedRef<FJsonObject>& Object)
	{
		FString Text;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
		FJsonSerializer::Serialize(Object, Writer);
		return Text + TEXT("\n");
	}

	// Sends all of a line. False when the connection broke.
	bool SendLine(FSocket* Client, const TSharedRef<FJsonObject>& Object)
	{
		const FTCHARToUTF8 Utf8(*LineOf(Object));
		int32 At = 0;
		while (At < Utf8.Length())
		{
			int32 Sent = 0;
			if (!Client->Send(reinterpret_cast<const uint8*>(Utf8.Get()) + At, Utf8.Length() - At, Sent) || Sent <= 0)
			{
				return false;
			}
			At += Sent;
		}
		return true;
	}

	TSharedRef<FJsonObject> Refusal(const FString& Code, const FString& Message)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("type"), TEXT("error"));
		Object->SetStringField(TEXT("code"), Code);
		Object->SetStringField(TEXT("message"), Message);
		return Object;
	}

	// A random text of 64 hex digits for this session.
	FString NewToken()
	{
		return FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower() + FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
	}

	FString PluginVersion()
	{
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("PlynthLink"));
		return Plugin.IsValid() ? Plugin->GetDescriptor().VersionName : FString();
	}
}

bool FPlynthLinkServer::Start()
{
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!Sockets)
	{
		return false;
	}
	for (int32 Candidate = FirstPort; Candidate < FirstPort + PortCount && !Listener; ++Candidate)
	{
		TSharedRef<FInternetAddr> Address = Sockets->CreateInternetAddr();
		Address->SetIp(Loopback);
		Address->SetPort(Candidate);
		FSocket* Socket = Sockets->CreateSocket(NAME_Stream, TEXT("PlynthLink"), false);
		if (!Socket)
		{
			continue;
		}
		Socket->SetReuseAddr(false);
		if (Socket->Bind(*Address) && Socket->Listen(4))
		{
			Listener = Socket;
			Port = Candidate;
		}
		else
		{
			Sockets->DestroySocket(Socket);
		}
	}
	if (!Listener)
	{
		UE_LOG(LogTemp, Warning, TEXT("Plynth Link: no free port from %d to %d, so Plynth cannot send to this editor."), FirstPort, FirstPort + PortCount - 1);
		return false;
	}
	Token = NewToken();
	WriteLinkFile();
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FPlynthLinkServer::Tick), 0.0f);
	Thread = FRunnableThread::Create(this, TEXT("PlynthLinkServer"));
	UE_LOG(LogTemp, Log, TEXT("Plynth Link: listening on 127.0.0.1:%d"), Port);
	return true;
}

void FPlynthLinkServer::Shutdown()
{
	bStopping = true;
	if (TickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
		TickHandle.Reset();
	}
	if (Thread)
	{
		Thread->WaitForCompletion();
		delete Thread;
		Thread = nullptr;
	}
	while (OpenConnections.load() > 0)
	{
		FPlatformProcess::Sleep(0.01f);
	}
	if (Listener)
	{
		Listener->Close();
		ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Listener);
		Listener = nullptr;
	}
	FString Text;
	if (FFileHelper::LoadFileToString(Text, *LinkFilePath()) && Text.Contains(Token))
	{
		IFileManager::Get().Delete(*LinkFilePath(), false, true, true);
	}
}

uint32 FPlynthLinkServer::Run()
{
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	while (!bStopping)
	{
		bool bPending = false;
		if (!Listener->WaitForPendingConnection(bPending, FTimespan::FromMilliseconds(200)) || !bPending)
		{
			continue;
		}
		TSharedRef<FInternetAddr> Peer = Sockets->CreateInternetAddr();
		FSocket* Client = Listener->Accept(*Peer, TEXT("PlynthLinkClient"));
		if (!Client)
		{
			continue;
		}
		uint32 PeerIp = 0;
		Peer->GetIp(PeerIp);
		if (PeerIp != Loopback)
		{
			Client->Close();
			Sockets->DestroySocket(Client);
			continue;
		}
		++OpenConnections;
		Async(EAsyncExecution::Thread, [this, Client]()
		{
			Serve(Client);
			Client->Close();
			ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Client);
			--OpenConnections;
		});
	}
	return 0;
}

void FPlynthLinkServer::Serve(FSocket* Client)
{
	TArray<uint8> Buffer;
	uint8 Chunk[8192];
	const double GiveUp = FPlatformTime::Seconds() + 30.0;
	while (!bStopping && FPlatformTime::Seconds() < GiveUp)
	{
		const int32 End = Buffer.Find('\n');
		if (End != INDEX_NONE)
		{
			const FString Line = FString(FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(Buffer.GetData()), End));
			Answer(Client, Line);
			return;
		}
		if (Buffer.Num() > MaxLineBytes)
		{
			SendLine(Client, Refusal(TEXT("too_large"), TEXT("The request is too large.")));
			return;
		}
		if (!Client->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(200)))
		{
			continue;
		}
		int32 Read = 0;
		if (!Client->Recv(Chunk, sizeof(Chunk), Read) || Read <= 0)
		{
			return;
		}
		Buffer.Append(Chunk, Read);
	}
}

void FPlynthLinkServer::Answer(FSocket* Client, const FString& Line)
{
	TSharedPtr<FJsonObject> Request;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Line);
	if (!FJsonSerializer::Deserialize(Reader, Request) || !Request.IsValid())
	{
		SendLine(Client, Refusal(TEXT("bad_request"), TEXT("The request is not a JSON object.")));
		return;
	}
	FString Given;
	if (!Request->TryGetStringField(TEXT("token"), Given) || Given.Len() != Token.Len() || !Given.Equals(Token, ESearchCase::CaseSensitive))
	{
		SendLine(Client, Refusal(TEXT("bad_token"), TEXT("The token does not match this editor's session.")));
		return;
	}
	const FString Type = Request->GetStringField(TEXT("type"));
	if (Type == TEXT("ping"))
	{
		TSharedRef<FJsonObject> Pong = MakeShared<FJsonObject>();
		Pong->SetStringField(TEXT("type"), TEXT("pong"));
		Pong->SetNumberField(TEXT("protocol"), UPlynthLinkLibrary::GetProtocolVersion());
		Pong->SetStringField(TEXT("plugin_version"), PluginVersion());
		Pong->SetStringField(TEXT("engine_version"), FEngineVersion::Current().ToString(EVersionComponent::Patch));
		Pong->SetStringField(TEXT("project_name"), FApp::GetProjectName());
		Pong->SetStringField(TEXT("project_root"), FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
		Pong->SetNumberField(TEXT("pid"), FPlatformProcess::GetCurrentProcessId());
		Pong->SetBoolField(TEXT("busy"), bBusy.load());
		SendLine(Client, Pong);
		return;
	}
	if (Type == TEXT("python"))
	{
		bool bExpected = false;
		if (!bBusy.compare_exchange_strong(bExpected, true))
		{
			SendLine(Client, Refusal(TEXT("busy"), TEXT("Plynth Link is running another command.")));
			return;
		}
		RunPython(Client, Request->GetStringField(TEXT("mode")), Request->GetStringField(TEXT("command")));
		bBusy = false;
		return;
	}
	SendLine(Client, Refusal(TEXT("bad_request"), TEXT("Unknown request type.")));
}

// Runs the commands that wait, one each time the core ticker calls, outside any task of the task graph.
bool FPlynthLinkServer::Tick(float DeltaTime)
{
	TSharedPtr<FPythonRun, ESPMode::ThreadSafe> Run;
	if (!Pending.Dequeue(Run) || !Run.IsValid())
	{
		return true;
	}
	IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
	if (!Python || !Python->IsPythonAvailable())
	{
		Run->bSuccess = false;
		Run->Result = TEXT("Unreal's Python plugin is not available in this editor. Install Plynth Link again from Plynth, then restart Unreal.");
		Run->bDone = true;
		return true;
	}
	FPythonCommandEx Command;
	Command.Flags = EPythonCommandFlags::Unattended;
	Command.ExecutionMode = Run->Mode == TEXT("ExecuteStatement") ? EPythonCommandExecutionMode::ExecuteStatement
		: Run->Mode == TEXT("EvaluateStatement") ? EPythonCommandExecutionMode::EvaluateStatement
		: EPythonCommandExecutionMode::ExecuteFile;
	Command.Command = Run->Command;
	GLog->AddOutputDevice(Run.Get());
	Run->bSuccess = Python->ExecPythonCommandEx(Command);
	GLog->RemoveOutputDevice(Run.Get());
	Run->Result = Command.CommandResult;
	Run->bDone = true;
	return true;
}

void FPlynthLinkServer::RunPython(FSocket* Client, const FString& Mode, const FString& Command)
{
	TSharedRef<FPythonRun, ESPMode::ThreadSafe> Run = MakeShared<FPythonRun, ESPMode::ThreadSafe>();
	Run->Mode = Mode;
	Run->Command = Command;
	Pending.Enqueue(Run);
	bool bConnected = true;
	auto Drain = [&]()
	{
		TPair<FString, FString> Entry;
		while (Run->Lines.Dequeue(Entry))
		{
			if (!bConnected)
			{
				continue;
			}
			TSharedRef<FJsonObject> Output = MakeShared<FJsonObject>();
			Output->SetStringField(TEXT("type"), TEXT("output"));
			Output->SetStringField(TEXT("level"), Entry.Key);
			Output->SetStringField(TEXT("text"), Entry.Value);
			bConnected = SendLine(Client, Output);
		}
	};
	while (!Run->bDone && !bStopping)
	{
		Drain();
		FPlatformProcess::Sleep(0.05f);
	}
	Drain();
	if (!bConnected || !Run->bDone)
	{
		return;
	}
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("type"), TEXT("result"));
	Result->SetBoolField(TEXT("success"), Run->bSuccess);
	Result->SetStringField(TEXT("result"), Run->Result);
	SendLine(Client, Result);
}

FString FPlynthLinkServer::LinkFilePath() const
{
	return FPaths::Combine(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()), TEXT("PlynthLink"), TEXT("link.json"));
}

void FPlynthLinkServer::WriteLinkFile() const
{
	TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
	Object->SetStringField(TEXT("format"), TEXT("plynth-link-connection"));
	Object->SetNumberField(TEXT("version"), 1);
	Object->SetNumberField(TEXT("pid"), FPlatformProcess::GetCurrentProcessId());
	Object->SetNumberField(TEXT("port"), Port);
	Object->SetStringField(TEXT("token"), Token);
	Object->SetNumberField(TEXT("protocol"), UPlynthLinkLibrary::GetProtocolVersion());
	Object->SetStringField(TEXT("plugin_version"), PluginVersion());
	Object->SetStringField(TEXT("engine_version"), FEngineVersion::Current().ToString(EVersionComponent::Patch));
	FFileHelper::SaveStringToFile(LineOf(Object), *LinkFilePath(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
