// Name resolution for the offline BSD service: GetHostByName parses IPv4 literals, which local UDP sockets use; every other name fails with ENETDOWN and no query is made.
// hostent is {name, aliases, s32 family, s32 length, addresses} (Horizon's), copied field by field.
#include "hle.h"
#include "hle_net.h"
#include <arpa/inet.h>
#include <netdb.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

enum { NX_EINVAL = 22, NX_ENETDOWN_OFFLINE = 50 };
typedef struct { char *name; char **aliases; int32_t family, length; char **addresses; } nx_hostent;
_Static_assert(sizeof(nx_hostent) == 32 && offsetof(nx_hostent, addresses) == 24, "Horizon hostent");

// The entry stays valid until the thread's next GetHostByName, as Horizon's does
void *dm_net_gethostbyname(const char *name) {
    static __thread struct { nx_hostent entry; char name[NI_MAXHOST]; char *aliases[1], *addresses[2]; uint32_t address; } h;
    if (!name || strnlen(name, NI_MAXHOST) == NI_MAXHOST) { dm_sk_set_errno(NX_EINVAL); return NULL; }
    struct in_addr literal;
    if (inet_pton(AF_INET, name, &literal) != 1) { dm_sk_set_errno(NX_ENETDOWN_OFFLINE); return NULL; }
    memset(&h, 0, sizeof h); snprintf(h.name, sizeof h.name, "%s", name);
    h.address = literal.s_addr; h.addresses[0] = (char *)&h.address;
    h.entry = (nx_hostent){h.name, h.aliases, 2, 4, h.addresses};
    return &h.entry;
}
