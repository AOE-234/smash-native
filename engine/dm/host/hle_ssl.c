// nn::ssl context setup and certificate imports are local service operations, which work offline. No connection is ever made: every connection call fails.
// The SDK's constructors still run. The backend keys its contexts by the guest object's address, so the ID getters and destructors use that same registry.
// Initialize / Finalize (reference-counted) and the unsupported service calls stay in hle_net.c and hle_offline.c.
#include "hle.h"
#include "ssl_backend.h"

HLE_FORCE("_ZN2nn3ssl7ContextD1Ev", "nn::ssl: drop the backend's context at this address", void, h_ssl_CtxD1, void *self) { (void)dm_ssl_context_destroy(self); }
HLE_FORCE("_ZN2nn3ssl7ContextD2Ev", "nn::ssl: as Context's D1", void, h_ssl_CtxD2, void *self) { h_ssl_CtxD1(self); }
HLE_FORCE("_ZN2nn3ssl10ConnectionD1Ev", "nn::ssl: nothing to end (cut)", void, h_ssl_CnD1, void *self) { (void)self; }
HLE_FORCE("_ZN2nn3ssl10ConnectionD2Ev", "nn::ssl: as Connection's D1 (cut)", void, h_ssl_CnD2, void *self) { (void)self; }
HLE_FORCE("_ZN2nn3ssl7Context6CreateENS1_10SslVersionE", "nn::ssl: create a TLS context", Result, h_ssl_CtxCreate, void *self, unsigned version) { return dm_ssl_context_create(self, version); }
HLE_FORCE("_ZN2nn3ssl14ContextPrivate6CreateENS1_10SslVersionE", "nn::ssl: as Context::Create", Result, h_ssl_CtxPrivCreate, void *self, unsigned version) { return h_ssl_CtxCreate(self, version); }
HLE_FORCE("_ZN2nn3ssl7Context7DestroyEv", "nn::ssl: destroy a TLS context", Result, h_ssl_CtxDestroy, void *self) { return dm_ssl_context_destroy(self); }
HLE_FORCE("_ZN2nn3ssl7Context12GetContextIdEPm", "nn::ssl: return the context's ID, or 0 outside its lifetime", Result, h_ssl_CtxId, void *self, uint64_t *out) { return dm_ssl_context_id(self, out); }
HLE_FORCE("_ZN2nn3ssl7Context15ImportServerPkiEPmPKcjNS0_17CertificateFormatE", "nn::ssl: parse and register certificates in the context", Result, h_ssl_ImpSrv, void *self, uint64_t *id, const char *bytes, unsigned size, int format) { return dm_ssl_import_server(self, id, bytes, size, format); }
HLE_FORCE("_ZN2nn3ssl7Context15ImportClientPkiEPmPKcS4_jj", "nn::ssl: register an in-memory client identity for offline context setup", Result, h_ssl_ImpCli, void *self, uint64_t *id, const char *bytes, const char *password, unsigned size, unsigned password_size) { return dm_ssl_import_client(self, id, bytes, size, password, password_size); }
HLE_FORCE("_ZN2nn3ssl7Context9RemovePkiEm", "nn::ssl: remove a certificate registration from the context", Result, h_ssl_CtxRemovePki, void *self, uint64_t id) { return dm_ssl_remove_pki(self, id); }
HLE_FORCE("_ZN2nn3ssl10Connection6CreateEPNS0_7ContextE", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnCreate, void *self, void *ctx) { (void)self; (void)ctx; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection7DestroyEv", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnDestroy, void *self) { (void)self; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection19SetSocketDescriptorEi", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnSock, void *self, int fd) { (void)self; (void)fd; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection19GetSocketDescriptorEPi", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnGetSock, void *self, int *out) { (void)self; (void)out; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection11SetHostNameEPKcj", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnHost, void *self, const char *host, unsigned size) { (void)self; (void)host; (void)size; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection11GetHostNameEPcPjj", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnGetHost, void *self, char *host, unsigned *size, unsigned capacity) { (void)self; (void)host; (void)size; (void)capacity; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection9SetIoModeENS1_6IoModeE", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnIoMode, void *self, unsigned mode) { (void)self; (void)mode; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection9GetIoModeEPNS1_6IoModeE", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnGetIoMode, void *self, unsigned *out) { (void)self; (void)out; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection15SetVerifyOptionENS1_12VerifyOptionE", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnVerify, void *self, unsigned value) { (void)self; (void)value; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection15GetVerifyOptionEPNS1_12VerifyOptionE", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnGetVerify, void *self, unsigned *out) { (void)self; (void)out; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection19SetSessionCacheModeENS1_16SessionCacheModeE", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnCache, void *self, unsigned mode) { (void)self; (void)mode; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection19GetSessionCacheModeEPNS1_16SessionCacheModeE", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnGetCache, void *self, unsigned *out) { (void)self; (void)out; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl17ConnectionPrivate12SetIoTimeoutEj", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnTimeout, void *self, unsigned ms) { (void)self; (void)ms; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl17ConnectionPrivate12GetIoTimeoutEPj", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnGetTimeout, void *self, unsigned *out) { (void)self; (void)out; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection9SetOptionENS1_10OptionTypeEb", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnOption, void *self, int option, unsigned value) { (void)self; (void)option; (void)value; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection9GetOptionEPbNS1_10OptionTypeE", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnGetOption, void *self, void *out, int option) { (void)self; (void)out; (void)option; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection11DoHandshakeEv", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnHandshake, void *self) { (void)self; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection11DoHandshakeEPjS2_", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnHandshakeCerts, void *self, unsigned *size, unsigned *count) { (void)self; (void)size; (void)count; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection11DoHandshakeEPjS2_Pcj", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnHandshakeBuf, void *self, unsigned *size, unsigned *count, char *buffer, unsigned capacity) { (void)self; (void)size; (void)count; (void)buffer; (void)capacity; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection19SetServerCertBufferEPcj", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnCertBuf, void *self, char *buffer, unsigned capacity) { (void)self; (void)buffer; (void)capacity; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection29GetNeededServerCertBufferSizeEPj", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnCertSize, void *self, unsigned *out) { (void)self; (void)out; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection19GetServerCertDetailEPNS1_16ServerCertDetailEPKcj", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnCertDetail, void *self, void *out, const char *buffer, unsigned index) { (void)self; (void)out; (void)buffer; (void)index; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection4ReadEPcPij", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnReadN, void *self, char *buffer, int *out, unsigned size) { (void)self; (void)buffer; (void)out; (void)size; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection4ReadEPcj", "nn::ssl: offline, -1 (cut)", int, h_ssl_CnRead, void *self, char *buffer, unsigned size) { (void)self; (void)buffer; (void)size; return -1; }
HLE_FORCE("_ZN2nn3ssl10Connection5WriteEPKcPij", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnWriteN, void *self, const char *buffer, int *out, unsigned size) { (void)self; (void)buffer; (void)out; (void)size; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection5WriteEPKcj", "nn::ssl: offline, -1 (cut)", int, h_ssl_CnWrite, void *self, const char *buffer, unsigned size) { (void)self; (void)buffer; (void)size; return -1; }
HLE_FORCE("_ZN2nn3ssl10Connection4PeekEPcPij", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnPeek, void *self, char *buffer, int *out, unsigned size) { (void)self; (void)buffer; (void)size; return (out ? *out = 0 : 0, RES_FAIL); }
HLE_FORCE("_ZN2nn3ssl10Connection7PendingEPi", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnPendingN, void *self, int *out) { (void)self; (void)out; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection7PendingEv", "nn::ssl: offline, -1 (cut)", int, h_ssl_CnPending, void *self) { (void)self; return -1; }
HLE_FORCE("_ZN2nn3ssl10Connection4PollEPNS1_9PollEventES3_j", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnPoll, void *self, unsigned *out, const unsigned *events, unsigned ms) { (void)self; (void)out; (void)events; (void)ms; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection12GetLastErrorEPNS_6ResultE", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnLastErr, void *self, uint32_t *r) { (void)self; return (r ? *r = RES_FAIL : 0, RES_FAIL); }
HLE_FORCE("_ZN2nn3ssl10Connection18GetVerifyCertErrorEPNS_6ResultE", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnVerifyErr, void *self, uint32_t *r) { (void)self; return (r ? *r = RES_FAIL : 0, RES_FAIL); }
HLE_FORCE("_ZN2nn3ssl10Connection15GetConnectionIdEPm", "nn::ssl: offline, ID 0 (cut)", Result, h_ssl_CnId, void *self, uint64_t *out) { (void)self; return (out ? *out = 0 : 0, RES_OK); }
HLE_FORCE("_ZN2nn3ssl10Connection12GetContextIdEPm", "nn::ssl: offline, ID 0 (cut)", Result, h_ssl_CnCtxId, void *self, uint64_t *out) { (void)self; return (out ? *out = 0 : 0, RES_OK); }
HLE_FORCE("_ZN2nn3ssl10Connection13GetCipherInfoEPNS1_10CipherInfoE", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnCipher, void *self, void *out) { (void)self; (void)out; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection16SetNextAlpnProtoEPKhj", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnAlpn, void *self, const uint8_t *protocols, unsigned size) { (void)self; (void)protocols; (void)size; return RES_FAIL; }
HLE_FORCE("_ZN2nn3ssl10Connection16GetNextAlpnProtoEPNS1_14AlpnProtoStateEPhPjj", "nn::ssl: offline, fails (cut)", Result, h_ssl_CnGetAlpn, void *self, unsigned *state, uint8_t *buffer, unsigned *size, unsigned capacity) { (void)self; (void)state; (void)buffer; (void)size; (void)capacity; return RES_FAIL; }
// C interface
HLE_FORCE("nnsslContextCreate", "nn::ssl C interface, as the C++ member", Result, h_nssl_CtxCreate, void *self, unsigned version) { return h_ssl_CtxCreate(self, version); }
HLE_FORCE("nnsslContextDestroy", "nn::ssl C interface, as the C++ member", Result, h_nssl_CtxDestroy, void *self) { return h_ssl_CtxDestroy(self); }
HLE_FORCE("nnsslContextGetContextId", "nn::ssl C interface, as the C++ member", Result, h_nssl_CtxId, void *self, uint64_t *out) { return h_ssl_CtxId(self, out); }
HLE_FORCE("nnsslConnectionCreate", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnCreate, void *self, void *ctx) { (void)self; (void)ctx; return RES_FAIL; }
HLE_FORCE("nnsslConnectionDestroy", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnDestroy, void *self) { (void)self; return RES_FAIL; }
HLE_FORCE("nnsslConnectionSetSocketDescriptor", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnSock, void *self, int fd) { (void)self; (void)fd; return RES_FAIL; }
HLE_FORCE("nnsslConnectionGetSocketDescriptor", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnGetSock, void *self, int *out) { (void)self; (void)out; return RES_FAIL; }
HLE_FORCE("nnsslConnectionSetHostName", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnHost, void *self, const char *host, unsigned size) { (void)self; (void)host; (void)size; return RES_FAIL; }
HLE_FORCE("nnsslConnectionGetHostName", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnGetHost, void *self, char *host, unsigned *size, unsigned capacity) { (void)self; (void)host; (void)size; (void)capacity; return RES_FAIL; }
HLE_FORCE("nnsslConnectionSetIoMode", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnIoMode, void *self, unsigned mode) { (void)self; (void)mode; return RES_FAIL; }
HLE_FORCE("nnsslConnectionGetIoMode", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnGetIoMode, void *self, unsigned *out) { (void)self; (void)out; return RES_FAIL; }
HLE_FORCE("nnsslConnectionSetVerifyOption", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnVerify, void *self, unsigned value) { (void)self; (void)value; return RES_FAIL; }
HLE_FORCE("nnsslConnectionGetVerifyOption", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnGetVerify, void *self, unsigned *out) { (void)self; (void)out; return RES_FAIL; }
HLE_FORCE("nnsslConnectionSetSessionCacheMode", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnCache, void *self, unsigned mode) { (void)self; (void)mode; return RES_FAIL; }
HLE_FORCE("nnsslConnectionSetOption", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnOption, void *self, int option, unsigned value) { (void)self; (void)option; (void)value; return RES_FAIL; }
HLE_FORCE("nnsslConnectionGetOption", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnGetOption, void *self, void *out, int option) { (void)self; (void)out; (void)option; return RES_FAIL; }
HLE_FORCE("nnsslConnectionDoHandshake", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnHandshake, void *self) { (void)self; return RES_FAIL; }
HLE_FORCE("nnsslConnectionDoHandshakeWithCertBuffer", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnHandshakeCerts, void *self, unsigned *size, unsigned *count) { (void)self; (void)size; (void)count; return RES_FAIL; }
HLE_FORCE("nnsslConnectionDoHandshakeWithBuffer", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnHandshakeBuf, void *self, unsigned *size, unsigned *count, char *buffer, unsigned capacity) { (void)self; (void)size; (void)count; (void)buffer; (void)capacity; return RES_FAIL; }
HLE_FORCE("nnsslConnectionSetServerCertBuffer", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnCertBuf, void *self, char *buffer, unsigned capacity) { (void)self; (void)buffer; (void)capacity; return RES_FAIL; }
HLE_FORCE("nnsslConnectionGetServerCertDetail", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnCertDetail, void *self, void *out, const char *buffer, unsigned index) { (void)self; (void)out; (void)buffer; (void)index; return RES_FAIL; }
HLE_FORCE("nnsslConnectionRead", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnReadN, void *self, char *buffer, int *out, unsigned size) { (void)self; (void)buffer; (void)out; (void)size; return RES_FAIL; }
HLE_FORCE("nnsslConnectionWrite", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnWriteN, void *self, const char *buffer, int *out, unsigned size) { (void)self; (void)buffer; (void)out; (void)size; return RES_FAIL; }
HLE_FORCE("nnsslConnectionPeek", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnPeek, void *self, char *buffer, int *out, unsigned size) { (void)self; (void)buffer; (void)out; (void)size; return RES_FAIL; }
HLE_FORCE("nnsslConnectionPending", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnPendingN, void *self, int *out) { (void)self; (void)out; return RES_FAIL; }
HLE_FORCE("nnsslConnectionPoll", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnPoll, void *self, unsigned *out, const unsigned *events, unsigned ms) { (void)self; (void)out; (void)events; (void)ms; return RES_FAIL; }
HLE_FORCE("nnsslConnectionGetVerifyCertError", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnVerifyErr, void *self, uint32_t *r) { (void)self; (void)r; return RES_FAIL; }
HLE_FORCE("nnsslConnectionGetConnectionId", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnId, void *self, uint64_t *out) { (void)self; (void)out; return RES_FAIL; }
HLE_FORCE("nnsslConnectionGetContextId", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnCtxId, void *self, uint64_t *out) { (void)self; (void)out; return RES_FAIL; }
HLE_FORCE("nnsslConnectionSetNextAlpnProto", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnAlpn, void *self, const uint8_t *protocols, unsigned size) { (void)self; (void)protocols; (void)size; return RES_FAIL; }
HLE_FORCE("nnsslConnectionGetNextAlpnProto", "nn::ssl C interface, offline, fails (cut)", Result, h_nssl_CnGetAlpn, void *self, unsigned *state, uint8_t *buffer, unsigned *size, unsigned capacity) { (void)self; (void)state; (void)buffer; (void)size; (void)capacity; return RES_FAIL; }
