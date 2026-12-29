// Offline name resolution (hle_net_resolve.c): IPv4 literals in Horizon's hostent, ENETDOWN for every other name.
#include "../hle_net_resolve.c"

static int checks, failed;
#define CHECK(c, what) do { checks++; if (!(c)) { failed++; fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, what); } } while (0)
static int t_errno;
void dm_sk_set_errno(int error) { t_errno = error; }
static uint32_t entry_address(const nx_hostent *h, int i) { uint32_t v; memcpy(&v, h->addresses[i], 4); return ntohl(v); }

int main(void) {
    nx_hostent *h = dm_net_gethostbyname("0.0.0.0");
    CHECK(h && h->addresses[0] && entry_address(h, 0) == 0 && !h->addresses[1], "offline wildcard address for bind");
    h = dm_net_gethostbyname("127.0.0.1");
    CHECK(h && entry_address(h, 0) == 0x7f000001, "offline loopback address");
    h = dm_net_gethostbyname("192.168.1.20");
    CHECK(h && h->family == 2 && h->length == 4 && entry_address(h, 0) == 0xc0a80114 && !h->addresses[1] && !strcmp(h->name, "192.168.1.20") && !h->aliases[0], "numeric hostent");
    t_errno = 0; CHECK(!dm_net_gethostbyname("example.test") && t_errno == 50, "offline hostname fails with ENETDOWN");
    t_errno = 0; CHECK(!dm_net_gethostbyname(NULL) && t_errno == 22, "no name fails with EINVAL");
    char longname[NI_MAXHOST + 1]; memset(longname, 'a', sizeof longname); longname[NI_MAXHOST] = 0;
    t_errno = 0; CHECK(!dm_net_gethostbyname(longname) && t_errno == 22, "a name over NI_MAXHOST fails with EINVAL");
    printf("t_net_resolve: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
