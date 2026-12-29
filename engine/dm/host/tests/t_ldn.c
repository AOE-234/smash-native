// nn::ldn offline (hle_ldn.c): every function is taken over once, fails, and leaves the outputs the game reads at zero.
#include "../hle_ldn.c"
#include <mach-o/getsect.h>
#include <stdio.h>
#include <string.h>

static int g_bound, g_auto = -1;
void hle_bind_system_event(void *ev, int autoclear) { (void)ev; g_bound++; g_auto = autoclear; }

extern const struct mach_header_64 _mh_execute_header;
static int checks, fails;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; fprintf(stderr, "FAIL: %s\n", msg); } } while (0)

static void *hook(const char *name) {
    unsigned long bytes = 0;
    const hle_force_ent *e = (const hle_force_ent *)getsectiondata(&_mh_execute_header, "__DATA", "swforce", &bytes);
    void *fn = NULL;
    unsigned count = 0;
    for (size_t i = 0; e && i < bytes / sizeof *e; i++) {
        if (strcmp(e[i].name, name)) continue;
        count++; fn = e[i].fn;
        CHECK(e[i].why && e[i].why[0], "takeover has a reason");
    }
    CHECK(count == 1 && fn, name);
    return count == 1 ? fn : NULL;
}

static void check_offline_hooks(void) {
    const char *names[] = {
        "_ZN2nn3ldn10InitializeEv",
        "_ZN2nn3ldn11SetProtocolENS0_8ProtocolE",
        "_ZN2nn3ldn8FinalizeEv",
        "_ZN2nn3ldn8GetStateEv",
        "_ZN2nn3ldn22AttachStateChangeEventEPNS_2os15SystemEventTypeE",
        "_ZN2nn3ldn11OpenStationEv",
        "_ZN2nn3ldn12CloseStationEv",
        "_ZN2nn3ldn15OpenAccessPointEv",
        "_ZN2nn3ldn16CloseAccessPointEv",
        "_ZN2nn3ldn10DisconnectEv",
        "_ZN2nn3ldn14DestroyNetworkEv",
        "_ZN2nn3ldn4ScanEPNS0_11NetworkInfoEPiiRKNS0_10ScanFilterEi",
        "_ZN2nn3ldn11ScanPrivateEPNS0_11NetworkInfoEPiiRKNS0_10ScanFilterEi",
        "_ZN2nn3ldn13CreateNetworkERKNS0_13NetworkConfigERKNS0_14SecurityConfigERKNS0_10UserConfigE",
        "_ZN2nn3ldn20CreateNetworkPrivateERKNS0_13NetworkConfigERKNS0_14SecurityConfigERKNS0_17SecurityParameterERKNS0_10UserConfigEiPKNS0_12AddressEntryE",
        "_ZN2nn3ldn7ConnectERKNS0_11NetworkInfoERKNS0_14SecurityConfigERKNS0_10UserConfigEiNS0_13ConnectOptionE",
        "_ZN2nn3ldn14ConnectPrivateERKNS0_13NetworkConfigERKNS0_14SecurityConfigERKNS0_17SecurityParameterERKNS0_10UserConfigEiNS0_13ConnectOptionE",
        "_ZN2nn3ldn14GetNetworkInfoEPNS0_11NetworkInfoE",
        "_ZN2nn3ldn14GetNetworkInfoEPNS0_11NetworkInfoEPNS0_16NodeLatestUpdateEi",
        "_ZN2nn3ldn14GetIpv4AddressEPNS0_11Ipv4AddressEPNS0_10SubnetMaskE",
        "_ZN2nn3ldn20GetSecurityParameterEPNS0_17SecurityParameterE",
        "_ZN2nn3ldn16SetAdvertiseDataEPKvm",
        "_ZN2nn3ldn19GetDisconnectReasonEv",
        "_ZN2nn3ldn20AddAcceptFilterEntryENS0_10MacAddressE",
        "_ZN2nn3ldn17ClearAcceptFilterEv",
        "_ZN2nn3ldn22SetStationAcceptPolicyENS0_12AcceptPolicyE",
        "_ZN2nn3ldn6RejectENS0_11Ipv4AddressE",
        "_ZN2nn3ldn16GetNetworkConfigEPNS0_13NetworkConfigE",
        "_ZN2nn3ldn32SetWirelessControllerRestrictionENS0_29WirelessControllerRestrictionE",
    };
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) (void)hook(names[i]);

    int count = 7;
    uint32_t ip = 1, mask = 2;
    uint8_t ni[0x480], other[0x100] = {0};
    CHECK(h_ldn_Init() == RES_FAIL, "Initialize fails");
    CHECK(h_ldn_SetProtocol(4) == RES_FAIL, "SetProtocol fails");
    CHECK(h_ldn_State() == 0, "GetState is 0");
    CHECK(h_ldn_OpenAp() == RES_FAIL && h_ldn_OpenSta() == RES_FAIL && h_ldn_CloseAp() == RES_FAIL && h_ldn_CloseSta() == RES_FAIL, "opening and closing a role fails");
    CHECK(h_ldn_Scan(ni, &count, 1, NULL, 0) == RES_FAIL && count == 0, "Scan fails and zeros the count");
    count = 7; CHECK(h_ldn_ScanP(ni, &count, 1, NULL, 0) == RES_FAIL && count == 0, "ScanPrivate fails and zeros the count");
    CHECK(h_ldn_Create(other, other, other) == RES_FAIL && h_ldn_Destroy() == RES_FAIL && h_ldn_Disc() == RES_FAIL, "CreateNetwork, DestroyNetwork and Disconnect fail");
    CHECK(h_ldn_Connect(ni, other, other, 1, 0) == RES_FAIL && h_ldn_ConnectP(other, other, other, other, 1, 0) == RES_FAIL, "Connect and ConnectPrivate fail");
    CHECK(h_ldn_Ip(&ip, &mask) == RES_FAIL && ip == 0 && mask == 0, "GetIpv4Address fails and zeros its outputs");
    CHECK(h_ldn_NetInfo(ni) == RES_FAIL && h_ldn_NetInfoUpd(ni, NULL, 0) == RES_FAIL, "GetNetworkInfo fails");
    CHECK(h_ldn_DiscReason() == 0, "GetDisconnectReason is 0");
    CHECK(h_ldn_WirelessControllerRestriction(0) == RES_FAIL, "SetWirelessControllerRestriction fails");
    h_ldn_Attach(&count); CHECK(g_bound == 1 && g_auto == 0, "the state event is bound once, not autoclear, and never signalled");
    h_ldn_Fini();
}

int main(void) {
    check_offline_hooks();
    printf("t_ldn: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
