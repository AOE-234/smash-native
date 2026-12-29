// nn::ssl offline (hle_ssl.c / hle_ssl_apple.m) through the game's own entry points: certificate contexts work locally, every connection call fails. test_ssl_context.py makes an
// ephemeral test CA and client identity; nothing reaches the user's keychain or the system's trust settings.
#include "../hle_net.c"
#include "../hle_ssl.c"
#import <Foundation/Foundation.h>
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

__thread _Atomic int dm_host_work;
void dm_guest_sleep_ns(int64_t ns) { struct timespec ts = {ns / 1000000000, ns % 1000000000}; nanosleep(&ts, NULL); }
void dm_guest_cond_wait_ns(pthread_cond_t *c, pthread_mutex_t *m, int64_t ns) { struct timespec ts = {ns / 1000000000, ns % 1000000000}; pthread_cond_timedwait_relative_np(c, m, &ts); }
uint64_t guest_ns(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec; }
int dm_detclock_enabled(void) { return 0; }

static int checks, failed;
#define CHECK(c, what) do { checks++; if (!(c)) { failed++; fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, what); } } while (0)
static NSData *g_ca_pem;
static char g_ctx[64], g_conn[64];   // stand-ins for the game's nn::ssl::Context / Connection objects: the backend must never write them

static int offline_checks(NSData *client_pki) {
    uint64_t id = 7; uint32_t r = 7; int n = 7; char b[4];
    CHECK(h_ssl_Initialize() == RES_OK, "initialize the local SSL service");
    CHECK(h_ssl_CtxCreate(g_ctx, 32) == RES_OK, "create a context without network access");
    uint64_t cpp_id = 0;
    CHECK(h_ssl_CtxId(g_ctx, &cpp_id) == RES_OK && cpp_id && h_nssl_CtxId(g_ctx, &id) == RES_OK && id == cpp_id, "both interfaces report the same live context ID");
    uint64_t pki = 0;
    CHECK(h_ssl_ImpSrv(g_ctx, &pki, g_ca_pem.bytes, (unsigned)g_ca_pem.length, 1) == RES_OK && pki, "register a valid CA locally");
    CHECK(h_ssl_CtxRemovePki(g_ctx, pki) == RES_OK, "remove the certificate registration");
    CHECK(h_ssl_CtxRemovePki(g_ctx, pki) == RES_FAIL, "the removed certificate ID is invalid");
    id = 7; CHECK(h_ssl_ImpSrv(g_ctx, &id, "x", 1, 1) == RES_FAIL && id == 0, "reject malformed certificates");
    const char *password = "nxnative-test";
    unsigned client_size = (unsigned)client_pki.length, password_size = (unsigned)strlen(password);
    id = 7; CHECK(h_ssl_ImpCli(g_ctx, &id, client_pki.bytes, "wrong", client_size, 5) == RES_FAIL && id == 0, "reject a wrong PKCS#12 password");
    uint64_t client_id = 0;
    CHECK(h_ssl_ImpCli(g_ctx, &client_id, client_pki.bytes, password, client_size, password_size) == RES_OK && client_id, "register a client identity in memory");
    CHECK(h_ssl_ImpCli(g_ctx, &id, client_pki.bytes, password, client_size, password_size) == RES_FAIL && id == 0, "a context holds one client identity");
    CHECK(h_ssl_CtxRemovePki(g_ctx, client_id) == RES_OK, "remove the client identity");
    CHECK(h_ssl_CtxRemovePki(g_ctx, client_id) == RES_FAIL, "the removed client identity ID is invalid");
    CHECK(h_ssl_ImpCli(g_ctx, NULL, client_pki.bytes, password, client_size, password_size) == RES_OK, "a client identity has an optional output ID");
    CHECK(h_ssl_CnCreate(g_conn, g_ctx) == RES_FAIL && h_nssl_CnCreate(g_conn, g_ctx) == RES_FAIL, "Connection::Create fails, as before");
    CHECK(h_ssl_CnRead(g_conn, b, 4) == -1 && h_ssl_CnWrite(g_conn, b, 4) == -1, "the scalar Read / Write return -1, as before");
    CHECK(h_ssl_CnLastErr(g_conn, &r) == RES_FAIL && r == RES_FAIL, "GetLastError writes and returns the cut result, as before");
    CHECK(h_ssl_CnPeek(g_conn, b, &n, 4) == RES_FAIL && n == 0, "Peek fails with 0 bytes, as before");
    r = 7; CHECK(h_nssl_CnVerifyErr(g_conn, &r) == RES_FAIL && r == 7, "the C interface fails without writing, as before");
    CHECK(h_nssl_CnSock(g_conn, 64) == RES_FAIL && h_nssl_CnHandshake(g_conn) == RES_FAIL, "SetSocketDescriptor / DoHandshake fail");
    CHECK(h_ssl_CtxDestroy(g_ctx) == RES_OK && h_nssl_CtxCreate(g_ctx, 32) == RES_OK && h_nssl_CtxDestroy(g_ctx) == RES_OK, "destroy and recreate through either interface");
    CHECK(h_ssl_CtxPrivCreate(g_ctx, 32) == RES_OK, "the private Create uses the same backend");
    h_ssl_CtxD1(g_ctx);
    CHECK(h_ssl_CtxId(g_ctx, &id) == RES_OK && id == 0 && h_ssl_CtxCreate(g_ctx, 32) == RES_OK, "destruction clears the context and the address can be reused");
    CHECK(h_ssl_Finalize() == RES_OK && h_nssl_CtxId(g_ctx, &id) == RES_OK && id == 0, "the last Finalize clears live contexts offline");
    printf("t_ssl: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}

int main(int argc, char **argv) { @autoreleasepool {
    if (argc != 3) { fprintf(stderr, "usage: t_ssl <ca.pem> <client.p12>\n"); return 2; }
    g_ca_pem = [NSData dataWithContentsOfFile:@(argv[1])];
    NSData *client_pki = [NSData dataWithContentsOfFile:@(argv[2])];
    if (!g_ca_pem.length || !client_pki.length) return 2;
    return offline_checks(client_pki);
} }
