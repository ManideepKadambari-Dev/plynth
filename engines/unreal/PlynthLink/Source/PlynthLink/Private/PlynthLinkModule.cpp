#include "LinkServer.h"

#include "Misc/CommandLine.h"
#include "Modules/ModuleManager.h"

// Starts the connection Plynth sends through when the editor starts, and stops it when the editor closes.
class FPlynthLinkModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		if (!GIsEditor || IsRunningCommandlet())
		{
			return;
		}
		Server = MakeUnique<FPlynthLinkServer>();
		if (!Server->Start())
		{
			Server.Reset();
		}
	}

	virtual void ShutdownModule() override
	{
		if (Server)
		{
			Server->Shutdown();
			Server.Reset();
		}
	}

private:
	TUniquePtr<FPlynthLinkServer> Server;
};

IMPLEMENT_MODULE(FPlynthLinkModule, PlynthLink)
