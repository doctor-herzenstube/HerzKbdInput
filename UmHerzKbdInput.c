#include <windows.h>
#include <stdio.h>
#include <string.h>

#ifndef FILE_DEVICE_UNKNOWN
#define FILE_DEVICE_UNKNOWN 0x00000022
#endif

#ifndef METHOD_BUFFERED
#define METHOD_BUFFERED 0
#endif

#ifndef FILE_SPECIAL_ACCESS
#define FILE_SPECIAL_ACCESS 0
#endif

#ifndef CTL_CODE
#define CTL_CODE(DeviceType, Function, Method, Access) \
    ((DeviceType) << 16) | ((Access) << 14) | ((Function) << 2) | (Method)
#endif

#define NF_KEYBOARD_EVENT CTL_CODE(FILE_DEVICE_UNKNOWN, 0xf9005, METHOD_BUFFERED, FILE_SPECIAL_ACCESS)

typedef struct _NF_KEYBOARD_REQUEST {
    USHORT make_code;
    USHORT flags;
} NF_KEYBOARD_REQUEST, *PNF_KEYBOARD_REQUEST;

#define KEY_MAKE   0
#define KEY_BREAK  1

typedef struct {
    const char* name;
    USHORT code;
} KEY_CODE;

KEY_CODE keyCodes[] = {
    {"Space", 0x39}, {"Enter", 0x1C}, {"Tab", 0x0F}, {"Esc", 0x01},
    {"Backspace", 0x0E}, {"Delete", 0x53}, {"Insert", 0x52},
    {"Home", 0x47}, {"End", 0x4F}, {"PageUp", 0x49}, {"PageDown", 0x51},
    {"Up", 0x48}, {"Down", 0x50}, {"Left", 0x4B}, {"Right", 0x4D},
    {"LShift", 0x2A}, {"RShift", 0x36}, {"LCtrl", 0x1D}, {"RCtrl", 0x1D},
    {"LAlt", 0x38}, {"RAlt", 0x38}, {"CapsLock", 0x3A},
    {"A", 0x1E}, {"B", 0x30}, {"C", 0x2E}, {"D", 0x20}, {"E", 0x12},
    {"F", 0x21}, {"G", 0x22}, {"H", 0x23}, {"I", 0x17}, {"J", 0x24},
    {"K", 0x25}, {"L", 0x26}, {"M", 0x32}, {"N", 0x31}, {"O", 0x18},
    {"P", 0x19}, {"Q", 0x10}, {"R", 0x13}, {"S", 0x1F}, {"T", 0x14},
    {"U", 0x16}, {"V", 0x2F}, {"W", 0x11}, {"X", 0x2D}, {"Y", 0x15},
    {"Z", 0x2C},
    {"0", 0x0B}, {"1", 0x02}, {"2", 0x03}, {"3", 0x04}, {"4", 0x05},
    {"5", 0x06}, {"6", 0x07}, {"7", 0x08}, {"8", 0x09}, {"9", 0x0A},
    {"F1", 0x3B}, {"F2", 0x3C}, {"F3", 0x3D}, {"F4", 0x3E}, {"F5", 0x3F},
    {"F6", 0x40}, {"F7", 0x41}, {"F8", 0x42}, {"F9", 0x43}, {"F10", 0x44},
    {"F11", 0x57}, {"F12", 0x58},
    {NULL, 0}
};

#define DEFAULT_DRIVER_NAME L"HerzKbdInput"

USHORT FindKeyCode(const char* name) {
    for (int i = 0; keyCodes[i].name != NULL; i++) {
        if (_stricmp(keyCodes[i].name, name) == 0) {
            return keyCodes[i].code;
        }
    }
    return 0;
}

HANDLE OpenDriverDevice(const wchar_t* driverName) {
    wchar_t devicePath[256];
    swprintf_s(devicePath, _countof(devicePath), L"\\\\.\\%ls", driverName);
    
    HANDLE hDevice = CreateFileW(
        devicePath,
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        NULL,
        OPEN_EXISTING,
        0,
        NULL
    );
    
    return hDevice;
}

BOOL SendKeyboardEvent(HANDLE hDevice, USHORT makeCode, USHORT flags) {
    if (hDevice == INVALID_HANDLE_VALUE) {
        return FALSE;
    }
    
    NF_KEYBOARD_REQUEST request;
    DWORD bytesReturned;
    
    request.make_code = makeCode;
    request.flags = flags;
    
    BOOL result = DeviceIoControl(
        hDevice,
        NF_KEYBOARD_EVENT,
        &request,
        sizeof(request),
        NULL,
        0,
        &bytesReturned,
        NULL
    );
    
    Sleep(1);
    return result;
}

BOOL PressKey(HANDLE hDevice, USHORT makeCode) {
    if (!SendKeyboardEvent(hDevice, makeCode, KEY_MAKE)) {
        return FALSE;
    }
    
    Sleep(50);
    
    if (!SendKeyboardEvent(hDevice, makeCode, KEY_BREAK)) {
        return FALSE;
    }
    
    return TRUE;
}

void PrintUsage(const char* programName) {
    printf("Usage: %s <key1> [key2] [key3] ...\n\n", programName);
    printf("Examples:\n");
    printf("  %s A B C\n", programName);
    printf("  %s Enter Space Tab\n", programName);
    printf("  %s F1 F2 F3\n\n", programName);
    printf("Available keys:\n");
    printf("  Letters: A-Z\n");
    printf("  Numbers: 0-9\n");
    printf("  Function: F1-F12\n");
    printf("  Special: Space, Enter, Tab, Esc, Backspace, Delete, Insert\n");
    printf("  Arrows: Up, Down, Left, Right\n");
    printf("  Navigation: Home, End, PageUp, PageDown\n");
    printf("  Modifiers: LShift, RShift, LCtrl, RCtrl, LAlt, RAlt, CapsLock\n");
}

int main(int argc, char* argv[]) {
    if (argc < 2) {
        PrintUsage(argv[0]);
        return 1;
    }
    
    HANDLE hDevice = OpenDriverDevice(DEFAULT_DRIVER_NAME);
    if (hDevice == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        printf("Error: Failed to open driver device '%ls'\n", DEFAULT_DRIVER_NAME);
        printf("Error code: %lu\n", error);
        printf("Make sure driver is loaded and device name is correct.\n");
        return 1;
    }
    
    printf("Driver opened successfully. Sending keys...\n\n");
    
    int successCount = 0;
    int failCount = 0;
    
    for (int i = 1; i < argc; i++) {
        const char* keyName = argv[i];
        USHORT makeCode = FindKeyCode(keyName);
        
        if (makeCode == 0) {
            if (sscanf_s(keyName, "0x%hx", &makeCode) != 1 && 
                sscanf_s(keyName, "%hu", &makeCode) != 1) {
                printf("[ERROR] Unknown key: %s\n", keyName);
                failCount++;
                continue;
            }
        }
        
        printf("Pressing key: %s (scancode: 0x%02X)... ", keyName, makeCode);
        
        if (PressKey(hDevice, makeCode)) {
            printf("OK\n");
            successCount++;
        } else {
            printf("ERROR\n");
            failCount++;
        }
        
        Sleep(100);
    }
    
    CloseHandle(hDevice);
    
    printf("\n========================================\n");
    printf("Done! Success: %d, Errors: %d\n", successCount, failCount);
    
    return (failCount > 0) ? 1 : 0;
}

