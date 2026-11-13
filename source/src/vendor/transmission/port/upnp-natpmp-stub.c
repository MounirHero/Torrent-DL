/*
 * upnp-natpmp-stub.c — stub UPnP / NAT-PMP per il port PS5.
 *
 * Su PS5 il port forwarding via router non ha senso (l'utente non apre
 * porte per la console, e miniupnpc/libnatpmp richiederebbero altre due
 * librerie vendored). port-forwarding.c aspetta comunque questi simboli:
 * gli stub riportano TR_PORT_UNMAPPED, quindi il port forwarding risulta
 * semplicemente "non riuscito" e il client lavora in modalita' normale
 * (connessioni in uscita, che e' cio' che conta per scaricare).
 */
#include "trconfig.h"

#include <stdbool.h>

#include "transmission.h"   /* tr_port */
#include "utils.h"          /* tr_new0 / tr_free */
#include "upnp.h"
#include "natpmp_local.h"

struct tr_upnp { int unused; };
struct tr_natpmp { int unused; };

tr_upnp* tr_upnpInit(void)
{
    return tr_new0(tr_upnp, 1);
}

void tr_upnpClose(tr_upnp* handle)
{
    tr_free(handle);
}

int tr_upnpPulse(tr_upnp* handle, int port, bool isEnabled, bool doPortCheck)
{
    (void)handle; (void)port; (void)isEnabled; (void)doPortCheck;
    return TR_PORT_UNMAPPED;
}

tr_natpmp* tr_natpmpInit(void)
{
    return tr_new0(tr_natpmp, 1);
}

void tr_natpmpClose(tr_natpmp* handle)
{
    tr_free(handle);
}

int tr_natpmpPulse(tr_natpmp* handle, tr_port port, bool isEnabled, tr_port* public_port)
{
    (void)handle; (void)port; (void)isEnabled;
    if (public_port != NULL) *public_port = 0;
    return TR_PORT_UNMAPPED;
}
