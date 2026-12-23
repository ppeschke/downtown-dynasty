#include "Server.h"
#include "Client.h"
#include "common.h"
#include "ClientWindow.h"

struct Args
{
    bool server;
    bool client;
    uint8_t seats;
    uint8_t autoPlayers;
    string ip;
    string sessionFile = DEFAULT_SESSION_FILE;
    vector<string> settings;    // ids of the game settings the server plays with
};

Args g_args;
LogLevel g_logLevel = lINFO;    // --log-level changes it

uintptr_t g_hQuitEvent;

bool ParseArguments(int argc, char* argv[]);

// Sets g_logLevel from --log-level's value. False if there's no such level.
static bool SetLogLevel(const string& name)
{
    static const char* const names[] = { "debug", "verbose", "info", "warning", "error" };    // LogLevel's order
    for (int i = 0; i < 5; ++i)
    {
        if (name == names[i])
        {
            g_logLevel = static_cast<LogLevel>(i);
            return true;
        }
    }
    printf("There's no log level called \"%s\". The levels are: debug verbose info warning error\n", name.c_str());
    return false;
}

// --help: every option, then every setting. Keep it in step with ParseArguments.
static void PrintHelp()
{
    printf(
        "Downtown Dynasty\n"
        "\n"
        "Starts as a client, unless --server is given. Give both to host a game and play in it.\n"
        "\n"
        "Options (--name VALUE and --name=VALUE both work):\n"
        "  --server             Host a game, on TCP port %u.\n"
        "  --client             Play. Needed only along with --server.\n"
        "  --seats N            Seats in the game, AI players included. 1 to %u (default %u).\n"
        "  --auto-players N     How many of the seats are AI players (default 0).\n"
        "  --settings A B ...   The house rules to play with, listed below (default none).\n"
        "  --ip A.B.C.D         The server to connect to. Without it, the game asks; with --server,\n"
        "                       it's this computer.\n"
        "  --session-file NAME  Where the client remembers its seat (default %s).\n"
        "                       Two clients run from one folder need one each.\n"
        "  --log-level LEVEL    debug, verbose, info, warning or error (default info).\n"
        "  --help, -h           Show this.\n"
        "\n"
        "House rules (if two can't be played together, the one listed first here is used):\n",
        DD_PORT, MAX_PLAYERS, MAX_PLAYERS, DEFAULT_SESSION_FILE);
    for (const auto& setting : Settings::Summaries())
        printf("  %-20s %s\n", setting.first.c_str(), setting.second.c_str());
    printf("\nExample: DowntownDynasty.exe --server --client --seats 4 --auto-players 3 --settings warden no-auction\n");
}

int main(int argc, char* argv[])
{
    for (int i = 1; i < argc; ++i)
    {
        if (0 == strcmp(argv[i], "--help") || 0 == strcmp(argv[i], "-h"))
        {
            PrintHelp();
            return 0;
        }
    }
    uint8_t returnStatus = 0;
    uintptr_t serverThread = NULL;  //client thread will be handled in the client destructor
    // The server's log goes to stdout. Unbuffered, so a log redirected to a file is complete even if the
    // process is killed.
    setvbuf(stdout, nullptr, _IONBF, 0);
    g_hQuitEvent = CreateEventWrapper();
    Server* server = nullptr;
    Client* client = nullptr;
    string errorString;

    if (!ParseArguments(argc, argv))
    {
        errorString = "Error parsing arguments.";
        goto error;
    }

    if (g_args.server)
    {
        server = new Server(g_args.seats, g_args.autoPlayers, g_args.settings);
        serverThread = server->StartRunning();
        if (0 == serverThread)
        {
            errorString = "Could not start the server thread.";
            goto error;
        }
    }
    else
    {
        HideConsole();
    }

    if (g_args.client)
    {
        client = new Client(g_args.ip, g_args.sessionFile);    // with no address, the window asks for one
    }
    
    WaitFor(g_hQuitEvent, INFINITE);
    goto end;
error:
    printf("Error: %s\n", errorString.c_str());
    returnStatus = 1;
end:
    if (serverThread)
        WaitFor(serverThread, INFINITE);
    if (nullptr != server)
        delete server;

    if (nullptr != client)
        delete client;

    DestroyEventWrapper(g_hQuitEvent);

    return 0;
}

bool ParseArguments(int argc, char* argv[])
{
    g_args.server = false;
    g_args.client = false;
    g_args.seats = 0;
    g_args.autoPlayers = 0;
    int i;
    for (i = 1; i < argc; ++i)
    {
        if (0 == strcmp(argv[i], "--server"))
            g_args.server = true;
        else if (0 == strcmp(argv[i], "--client"))
            g_args.client = true;
        else if (0 == strncmp(argv[i], "--seats", 7))
        {
            if (strlen(argv[i]) == 7 && i + 1 < argc)
            {
                g_args.seats = atoi(argv[++i]);
            }
            else if (argv[i][7] == '=')
            {
                g_args.seats = atoi(&argv[i][8]);
            }
            else
                goto error;
        }
        else if (0 == strncmp(argv[i], "--auto-players", 14))
        {
            if (strlen(argv[i]) == 14 && i + 1 < argc)
            {
                g_args.autoPlayers = atoi(argv[++i]);
            }
            else if (argv[i][14] == '=')
            {
                g_args.autoPlayers = atoi(&argv[i][15]);
            }
            else
                goto error;
        }
        else if (0 == strncmp(argv[i], "--session-file", 14))
        {
            // Where the client keeps its seat's session (two clients on one PC need one each).
            if (argv[i][14] == '=')
                g_args.sessionFile = &argv[i][15];
            else if (argv[i][14] == '\0' && i + 1 < argc)
                g_args.sessionFile = argv[++i];
            else
                goto error;
            if (g_args.sessionFile.empty())
                goto error;
        }
        else if (0 == strncmp(argv[i], "--log-level", 11))
        {
            string level;
            if (argv[i][11] == '=')
                level = &argv[i][12];
            else if (argv[i][11] == '\0' && i + 1 < argc)
                level = argv[++i];
            else
                goto error;
            if (!SetLogLevel(level))
                return false;
        }
        else if (0 == strncmp(argv[i], "--settings", 10))
        {
            // The game settings, by id, separated by commas or spaces: --settings=per-diem,no-doubles or
            // --settings per-diem no-doubles. Every word up to the next "--" option is a setting.
            string list;
            if (argv[i][10] == '=')
                list = &argv[i][11];
            else if (argv[i][10] != '\0' || i + 1 >= argc)
                goto error;
            while (i + 1 < argc && 0 != strncmp(argv[i + 1], "--", 2))
                list += string(",") + argv[++i];
            if (list.empty())
                goto error;
            size_t start = 0;
            while (start <= list.size())
            {
                size_t comma = list.find(',', start);
                string id = list.substr(start, comma == string::npos ? string::npos : comma - start);
                if (!id.empty())
                {
                    if (!Settings::Known(id))
                    {
                        printf("There's no setting called \"%s\". The settings are:", id.c_str());
                        for (const string& known : Settings::KnownIds())
                            printf(" %s", known.c_str());
                        printf("\n");
                        return false;
                    }
                    g_args.settings.push_back(id);
                }
                if (comma == string::npos)
                    break;
                start = comma + 1;
            }
        }
        else if (0 == strncmp(argv[i], "--ip", 4))
        {
            if (argv[i][4] == '=')
            {
                g_args.ip = &argv[i][5];
            }
            else if (argv[i][4] == '\0' && i + 1 < argc)
            {
                g_args.ip = argv[++i];
            }
            else
                goto error;
        }
        else
        {
            goto error;
        }
    }
    goto end;

error:
    printf("Invalid argument, or its value is missing: %s\nRun with --help to see the options.\n", argv[i]);
    return false;
end:
    if (g_args.server && g_args.client && g_args.ip == "")
    {
        g_args.ip = "127.0.0.1";
    }
    if (!g_args.server && !g_args.client)
        g_args.client = true;
    return true;
}
