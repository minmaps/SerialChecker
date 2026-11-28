// Network adapters: current MAC (IP Helper), permanent MAC (NDIS OID) and registry NetworkAddress override.
#include "hw/Util.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <bluetoothapis.h>
#include <objbase.h>
#include <algorithm>
#include <memory>

namespace hw {
namespace {

constexpr DWORD kIoctlNdisQueryGlobalStats = 0x00170002;  // CTL_CODE(FILE_DEVICE_PHYSICAL_NETCARD, 0, METHOD_OUT_DIRECT, FILE_ANY_ACCESS)
constexpr DWORD kOid8023PermanentAddress = 0x01010101;
constexpr DWORD kOid8023CurrentAddress = 0x01010102;
constexpr const wchar_t* kNetClassKey = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e972-e325-11ce-bfc1-08002be10318}";

bool QueryOid(const std::string& adapterGuid, DWORD oid, BYTE (&mac)[6])
{
    std::wstring path = L"\\\\.\\" + Widen(adapterGuid);
    HANDLE h = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD ret = 0;
    BOOL ok = DeviceIoControl(h, kIoctlNdisQueryGlobalStats, &oid, sizeof(oid), mac, sizeof(mac), &ret, nullptr);
    CloseHandle(h);
    return ok && ret == 6;
}

Field MacField(const char* label, const BYTE* address, size_t length)
{
    return length ? MakeField(label, HexBytes(address, length)) : Unsupported(label, "Not available");
}

// Finds the adapter's instance key under the network class and reads NetworkAddress.
Field RegistryOverride(const std::string& adapterGuid)
{
    HKEY cls;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kNetClassKey, 0, KEY_READ | KEY_WOW64_64KEY, &cls) != ERROR_SUCCESS)
        return Unsupported("MAC [Registry]", "Access denied");
    std::wstring want = Widen(adapterGuid);
    Field result = Field{ "MAC [Registry]", "Not set", true };
    wchar_t name[256];
    for (DWORD i = 0;; ++i) {
        DWORD nameLen = _countof(name);
        LONG r = RegEnumKeyExW(cls, i, name, &nameLen, nullptr, nullptr, nullptr, nullptr);
        if (r == ERROR_NO_MORE_ITEMS) break;
        if (r != ERROR_SUCCESS) continue;
        wchar_t id[128]{};
        DWORD size = sizeof(id);
        if (RegGetValueW(cls, name, L"NetCfgInstanceId", RRF_RT_REG_SZ, nullptr, id, &size) != ERROR_SUCCESS) continue;
        if (_wcsicmp(id, want.c_str()) != 0) continue;
        wchar_t addr[64]{};
        size = sizeof(addr);
        if (RegGetValueW(cls, name, L"NetworkAddress", RRF_RT_REG_SZ, nullptr, addr, &size) == ERROR_SUCCESS && addr[0]) {
            std::string a = Narrow(addr);
            if (a.size() == 12) {
                std::string pretty;
                for (size_t k = 0; k < 12; k += 2) pretty += (k ? ":" : "") + a.substr(k, 2);
                a = pretty;
            }
            result = MakeField("MAC [Registry]", a);
        }
        break;
    }
    RegCloseKey(cls);
    return result;
}

// Bluetooth radios through BluetoothApis.dll, loaded on demand: editions without the Bluetooth stack lack it.
void AddBluetoothRadios(Section& section)
{
    HMODULE lib = LoadLibraryExW(L"BluetoothApis.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!lib) return;
    auto findFirst = (HBLUETOOTH_RADIO_FIND(WINAPI*)(const BLUETOOTH_FIND_RADIO_PARAMS*, HANDLE*))GetProcAddress(
        lib, "BluetoothFindFirstRadio");
    auto findNext = (BOOL(WINAPI*)(HBLUETOOTH_RADIO_FIND, HANDLE*))GetProcAddress(lib, "BluetoothFindNextRadio");
    auto findClose = (BOOL(WINAPI*)(HBLUETOOTH_RADIO_FIND))GetProcAddress(lib, "BluetoothFindRadioClose");
    auto getInfo = (DWORD(WINAPI*)(HANDLE, BLUETOOTH_RADIO_INFO*))GetProcAddress(lib, "BluetoothGetRadioInfo");
    if (findFirst && findNext && findClose && getInfo) {
        BLUETOOTH_FIND_RADIO_PARAMS params{ sizeof(params) };
        HANDLE radio = nullptr;
        HBLUETOOTH_RADIO_FIND find = findFirst(&params, &radio);
        for (bool more = find != nullptr; more; more = findNext(find, &radio) != FALSE) {
            BLUETOOTH_RADIO_INFO info{ sizeof(info) };
            if (getInfo(radio, &info) == ERROR_SUCCESS) {
                BYTE mac[6];
                for (int k = 0; k < 6; ++k) mac[k] = info.address.rgBytes[5 - k];  // stored least significant byte first
                Card c{ "Bluetooth Radio", "Bluetooth" };
                c.fields.push_back(MakeField("MAC Address", HexBytes(mac, 6)));
                c.fields.push_back(MakeField("Name", Narrow(info.szName)));
                section.cards.push_back(std::move(c));
            }
            CloseHandle(radio);
        }
        if (find) findClose(find);
    }
    FreeLibrary(lib);
}

// DHCPv6 client DUID: created once per install and kept across MAC changes. Its DUID-LLT / DUID-LL forms embed
// the MAC of the adapter it was generated from.
Card Dhcpv6Duid()
{
    Card c{ "DHCPv6", "Registry" };
    auto d = RegReadBinary(L"SYSTEM\\CurrentControlSet\\Services\\Tcpip6\\Parameters", L"Dhcpv6DUID");
    if (d.empty()) {
        c.fields.push_back(Field{ "Client DUID", "Not set", true });
        return c;
    }
    c.fields.push_back(MakeField("Client DUID", HexBytes(d.data(), d.size(), '-')));  // same format as ipconfig /all
    unsigned type = d.size() >= 2 ? d[0] << 8 | d[1] : 0;
    unsigned hwType = d.size() >= 4 ? d[2] << 8 | d[3] : 0;
    size_t macOffset = type == 1 ? 8 : type == 3 ? 4 : 0;  // LLT: type, hw type, time, MAC / LL: type, hw type, MAC
    if (macOffset && hwType == 1 && d.size() == macOffset + 6)
        c.fields.push_back(MakeField("DUID MAC", HexBytes(d.data() + macOffset, 6)));
    return c;
}

} // namespace

void CollectNetwork(std::vector<Section>& out)
{
    Section section{ "Network" };
    MIB_IF_TABLE2* raw = nullptr;
    if (GetIfTable2(&raw) == NO_ERROR) {
        const std::unique_ptr<MIB_IF_TABLE2, decltype(&FreeMibTable)> table(raw, FreeMibTable);
        for (ULONG i = 0; i < table->NumEntries; ++i) {
            const auto& a = table->Table[i];
            wchar_t guidText[39]{};
            StringFromGUID2(a.InterfaceGuid, guidText, _countof(guidText));
            const std::string guid = Narrow(guidText);
            const char* kind = a.Type == IF_TYPE_IEEE80211 ? "Wi-Fi" : a.Type == IF_TYPE_ETHERNET_CSMACD ? "Ethernet"
                                                                                                       : "IP Helper";
            const std::string alias = Narrow(a.Alias);
            std::string description = Narrow(a.Description);
            Card c{ description.empty() ? alias : std::move(description), kind };
            c.fields.push_back(MakeField("Name", alias));
            const size_t length = std::min<size_t>(a.PhysicalAddressLength, sizeof(a.PhysicalAddress));
            c.fields.push_back(MacField("MAC [Current]", a.PhysicalAddress, length));

            Field permanent = MacField("MAC [Permanent]", a.PermanentPhysicalAddress, length);
            const bool hasEthernetOid = length == 6 && (a.Type == IF_TYPE_ETHERNET_CSMACD || a.Type == IF_TYPE_IEEE80211);
            BYTE mac[6];
            if (hasEthernetOid && QueryOid(guid, kOid8023PermanentAddress, mac)) {
                Field ndis = MacField("MAC [Permanent]", mac, sizeof(mac));
                if (!ndis.placeholder) permanent = std::move(ndis);
            }
            c.fields.push_back(std::move(permanent));
            if (hasEthernetOid) {
                c.fields.push_back(QueryOid(guid, kOid8023CurrentAddress, mac) ? MacField("MAC [NDIS Current]", mac, sizeof(mac))
                                                                             : Unsupported("MAC [NDIS Current]"));
                c.fields.push_back(RegistryOverride(guid));
            }
            c.fields.push_back(MakeField("Interface GUID", guid.size() == 38 ? guid.substr(1, 36) : ""));
            c.fields.push_back(MakeField("Status", a.OperStatus == IfOperStatusUp ? "Connected" : "Disconnected"));
            section.cards.push_back(std::move(c));
        }
    }
    if (section.cards.empty()) section.cards.push_back({ "Network", "NDIS", { Unsupported("Status", "No adapter found") } });
    AddBluetoothRadios(section);
    section.cards.push_back(Dhcpv6Duid());
    out.push_back(std::move(section));
}

} // namespace hw
