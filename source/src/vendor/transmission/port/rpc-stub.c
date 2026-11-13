/*
 * rpc-stub.c — stub del server RPC di libtransmission.
 *
 * PSPlay ha la sua WebUI (net/pp_webui.c); il server RPC di transmission
 * richiederebbe evhttp (libevent_extra) e un thread in piu' per nulla.
 * session.c referenzia comunque i simboli tr_rpc* (salvataggio impostazioni,
 * chiusura sessione), quindi qui forniamo implementazioni no-op che
 * mantengono il contratto: server sempre "disabilitato", setter ignorati.
 */
#include "trconfig.h"

#include <stdbool.h>

#include "transmission.h"
#include "utils.h"           /* tr_new0 / tr_free */
#include "rpc-server.h"

struct tr_rpc_server
{
    tr_session* session;
    bool        isEnabled;
};

tr_rpc_server* tr_rpcInit(tr_session* session, tr_variant* settings)
{
    (void)settings;
    tr_rpc_server* s = tr_new0(tr_rpc_server, 1);
    s->session = session;
    s->isEnabled = false;
    return s;
}

void tr_rpcClose(tr_rpc_server** freeme)
{
    if (freeme != NULL && *freeme != NULL)
    {
        tr_free(*freeme);
        *freeme = NULL;
    }
}

void tr_rpcSetEnabled(tr_rpc_server* server, bool isEnabled)
{
    if (server != NULL) server->isEnabled = isEnabled;
}

bool tr_rpcIsEnabled(tr_rpc_server const* server)
{
    return server != NULL && server->isEnabled;
}

void tr_rpcSetPort(tr_rpc_server* server, tr_port port)
{
    (void)server; (void)port;
}

tr_port tr_rpcGetPort(tr_rpc_server const* server)
{
    (void)server;
    return 0;
}

void tr_rpcSetUrl(tr_rpc_server* server, char const* url)
{
    (void)server; (void)url;
}

char const* tr_rpcGetUrl(tr_rpc_server const* server)
{
    (void)server;
    return "";
}

int tr_rpcSetTest(tr_rpc_server const* server, char const* whitelist, char** allocme_errmsg)
{
    (void)server; (void)whitelist; (void)allocme_errmsg;
    return 0;
}

void tr_rpcSetWhitelistEnabled(tr_rpc_server* server, bool isEnabled)
{
    (void)server; (void)isEnabled;
}

bool tr_rpcGetWhitelistEnabled(tr_rpc_server const* server)
{
    (void)server;
    return false;
}

void tr_rpcSetWhitelist(tr_rpc_server* server, char const* whitelist)
{
    (void)server; (void)whitelist;
}

char const* tr_rpcGetWhitelist(tr_rpc_server const* server)
{
    (void)server;
    return "";
}

void tr_rpcSetHostWhitelistEnabled(tr_rpc_server* server, bool isEnabled)
{
    (void)server; (void)isEnabled;
}

void tr_rpcSetHostWhitelist(tr_rpc_server* server, char const* whitelist)
{
    (void)server; (void)whitelist;
}

void tr_rpcSetPassword(tr_rpc_server* server, char const* password)
{
    (void)server; (void)password;
}

char const* tr_rpcGetPassword(tr_rpc_server const* server)
{
    (void)server;
    return "";
}

void tr_rpcSetUsername(tr_rpc_server* server, char const* username)
{
    (void)server; (void)username;
}

char const* tr_rpcGetUsername(tr_rpc_server const* server)
{
    (void)server;
    return "";
}

void tr_rpcSetPasswordEnabled(tr_rpc_server* server, bool isEnabled)
{
    (void)server; (void)isEnabled;
}

bool tr_rpcIsPasswordEnabled(tr_rpc_server const* server)
{
    (void)server;
    return false;
}

char const* tr_rpcGetBindAddress(tr_rpc_server const* server)
{
    (void)server;
    return "0.0.0.0";
}
