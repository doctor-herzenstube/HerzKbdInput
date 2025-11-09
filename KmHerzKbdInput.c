#include <ntifs.h>
#include <ntddkbd.h>

#define NF_KEYBOARD_EVENT CTL_CODE(FILE_DEVICE_UNKNOWN, 0xf9005, METHOD_BUFFERED, FILE_SPECIAL_ACCESS)

PDEVICE_OBJECT DeviceObject;
UNICODE_STRING Dev, Dos;
FAST_MUTEX KeyboardMutex;

NTKERNELAPI NTSTATUS ObReferenceObjectByName(
    PUNICODE_STRING ObjectName,
    ULONG Attributes,
    PACCESS_STATE AccessState,
    ACCESS_MASK DesiredAccess,
    POBJECT_TYPE ObjectType,
    KPROCESSOR_MODE AccessMode,
    PVOID ParseContext,
    PVOID* Object
);

NTKERNELAPI NTSTATUS IoCreateDriver(
    PUNICODE_STRING DriverName,
    PDRIVER_INITIALIZE InitializationFunction
);

extern POBJECT_TYPE* IoDriverObjectType;

typedef VOID (*KeyboardClassServiceCallback)(
    PDEVICE_OBJECT DeviceObject,
    PKEYBOARD_INPUT_DATA InputDataStart,
    PKEYBOARD_INPUT_DATA InputDataEnd,
    PULONG InputDataConsumed
);

typedef struct _KEYBOARD_OBJECT {
    PDEVICE_OBJECT keyboard_device;
    KeyboardClassServiceCallback service_callback;
    USHORT unit_id;
} KEYBOARD_OBJECT, *PKEYBOARD_OBJECT;

typedef struct _NF_KEYBOARD_REQUEST {
    USHORT make_code;
    USHORT flags;
} NF_KEYBOARD_REQUEST, *PNF_KEYBOARD_REQUEST;

typedef struct _KEYBOARD_EVENT_DPC_DATA {
    KEYBOARD_INPUT_DATA kid;
    PKEYBOARD_OBJECT KeyboardObject;
} KEYBOARD_EVENT_DPC_DATA, *PKEYBOARD_EVENT_DPC_DATA;

KEYBOARD_OBJECT KeyboardObject = { 0 };
KDPC KeyboardEventDpcObj;

NTSTATUS InitializeKeyboardObject(PKEYBOARD_OBJECT KeyboardObject)
{
    if (!KeyboardObject) {
        return STATUS_INVALID_PARAMETER;
    }

    RtlZeroMemory(KeyboardObject, sizeof(KEYBOARD_OBJECT));

    UNICODE_STRING class_string;
    RtlInitUnicodeString(&class_string, L"\\Driver\\KbdClass");

    PDRIVER_OBJECT ClassDriverObject = NULL;
    NTSTATUS status = ObReferenceObjectByName(&class_string, OBJ_CASE_INSENSITIVE, NULL, 0, *IoDriverObjectType, KernelMode, NULL, (PVOID*)&ClassDriverObject);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    UNICODE_STRING port_string;
    RtlInitUnicodeString(&port_string, L"\\Driver\\i8042prt");

    PDRIVER_OBJECT PortDriverObject = NULL;
    status = ObReferenceObjectByName(&port_string, OBJ_CASE_INSENSITIVE, NULL, 0, *IoDriverObjectType, KernelMode, NULL, (PVOID*)&PortDriverObject);
    if (!NT_SUCCESS(status)) {
        ObDereferenceObject(ClassDriverObject);
        return status;
    }

    PVOID ClassDriverBase = ClassDriverObject->DriverStart;
    ULONG ClassDriverSize = ClassDriverObject->DriverSize;
    PVOID ClassDriverEnd = (PUCHAR)ClassDriverBase + ClassDriverSize;
    
    BOOLEAN found = FALSE;
    PDEVICE_OBJECT PortDevice = PortDriverObject->DeviceObject;

    while (PortDevice && !found) {
        PULONG_PTR DevExt = (PULONG_PTR)PortDevice->DeviceExtension;
        ULONG_PTR ExtSize = ((ULONG_PTR)PortDevice->DeviceObjectExtension - (ULONG_PTR)PortDevice->DeviceExtension) / sizeof(ULONG_PTR);

        PDEVICE_OBJECT ClassDevice = ClassDriverObject->DeviceObject;

        while (ClassDevice && !found) {
            for (ULONG_PTR i = 0; i < ExtSize - 1; i++) {
                if (DevExt[i] == (ULONG_PTR)ClassDevice) {
                    for (ULONG_PTR j = 1; j <= 5 && (i + j) < ExtSize; j++) {
                        ULONG_PTR val2 = DevExt[i + j];
                        
                        if (val2 >= (ULONG_PTR)ClassDriverBase && val2 < (ULONG_PTR)ClassDriverEnd) {
                            KeyboardObject->keyboard_device = ClassDevice;
                            KeyboardObject->service_callback = (PVOID)val2;
                            
                            USHORT unit_id = 0;
                            if (i > 0 && DevExt[i - 1] < 16) {
                                unit_id = (USHORT)DevExt[i - 1];
                            }
                            KeyboardObject->unit_id = unit_id;
                            
                            found = TRUE;
                            break;
                        }
                    }
                    break;
                }
            }
            ClassDevice = ClassDevice->NextDevice;
        }
        PortDevice = PortDevice->NextDevice;
    }

    ObDereferenceObject(ClassDriverObject);
    ObDereferenceObject(PortDriverObject);

    return found ? STATUS_SUCCESS : STATUS_NOT_FOUND;
}

VOID KeyboardEventDpcRoutine(
    PKDPC Dpc,
    PVOID DeferredContext,
    PVOID SystemArgument1,
    PVOID SystemArgument2
)
{
    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(DeferredContext);
    UNREFERENCED_PARAMETER(SystemArgument2);
    
    PKEYBOARD_EVENT_DPC_DATA DpcData = (PKEYBOARD_EVENT_DPC_DATA)SystemArgument1;
    if (!DpcData || !DpcData->KeyboardObject) {
        return;
    }
    
    KeyboardClassServiceCallback Callback = DpcData->KeyboardObject->service_callback;
    if (!Callback || !DpcData->KeyboardObject->keyboard_device) {
        ExFreePoolWithTag(DpcData, 'DPCK');
        return;
    }
    
    ULONG InputData = 0;
    PKEYBOARD_INPUT_DATA InputDataStart = &DpcData->kid;
    PKEYBOARD_INPUT_DATA InputDataEnd = InputDataStart + 1;
    
    __try {
        Callback(DpcData->KeyboardObject->keyboard_device, InputDataStart, InputDataEnd, &InputData);
    } __except(EXCEPTION_EXECUTE_HANDLER) {
    }
    
    ExFreePoolWithTag(DpcData, 'DPCK');
}

VOID KeyboardEvent(PKEYBOARD_OBJECT KeyboardObject, USHORT MakeCode, USHORT Flags)
{
    if (!KeyboardObject || !KeyboardObject->service_callback || !KeyboardObject->keyboard_device) {
        return;
    }

    KEYBOARD_INPUT_DATA kid = { 0 };
    LARGE_INTEGER SystemTime;

    kid.UnitId = KeyboardObject->unit_id;
    kid.MakeCode = MakeCode;
    kid.Flags = Flags;
    kid.Reserved = 0xFFFF;
    
    KeQuerySystemTime(&SystemTime);
    kid.ExtraInformation = (ULONG)(SystemTime.QuadPart / 10000);

    PKEYBOARD_EVENT_DPC_DATA DpcData = (PKEYBOARD_EVENT_DPC_DATA)ExAllocatePoolWithTag(
        NonPagedPool, sizeof(KEYBOARD_EVENT_DPC_DATA), 'DPCK');
    
    if (!DpcData) {
        return;
    }
    
    RtlCopyMemory(&DpcData->kid, &kid, sizeof(KEYBOARD_INPUT_DATA));
    DpcData->KeyboardObject = KeyboardObject;
    
    KIRQL OldIrql;
    KeRaiseIrql(DISPATCH_LEVEL, &OldIrql);
    BOOLEAN DpcQueued = KeInsertQueueDpc(&KeyboardEventDpcObj, DpcData, NULL);
    KeLowerIrql(OldIrql);
    
    if (!DpcQueued) {
        ULONG InputData = 0;
        PKEYBOARD_INPUT_DATA InputDataStart = &kid;
        PKEYBOARD_INPUT_DATA InputDataEnd = InputDataStart + 1;
        
        if (KeyboardObject->service_callback) {
            KeyboardObject->service_callback(KeyboardObject->keyboard_device, InputDataStart, InputDataEnd, &InputData);
        }
        ExFreePoolWithTag(DpcData, 'DPCK');
    }

    LARGE_INTEGER DelayInterval;
    DelayInterval.QuadPart = -10000;
    KeDelayExecutionThread(KernelMode, FALSE, &DelayInterval);
}

VOID CleanupDriverResources(PDRIVER_OBJECT DriverObject)
{
    if (!DriverObject) {
        return;
    }

    RtlZeroMemory(&KeyboardObject, sizeof(KEYBOARD_OBJECT));

    if (Dos.Buffer) {
        IoDeleteSymbolicLink(&Dos);
    }

    if (DriverObject->DeviceObject) {
        IoDeleteDevice(DriverObject->DeviceObject);
    }
}

NTSTATUS MajorHandle(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    UNREFERENCED_PARAMETER(DeviceObject);
    NTSTATUS status = STATUS_INVALID_PARAMETER;
    ULONG bytes_io = 0;
    PIO_STACK_LOCATION pio = IoGetCurrentIrpStackLocation(Irp);
    ULONG IOCTL = pio->Parameters.DeviceIoControl.IoControlCode;

    if (!KeyboardObject.service_callback || !KeyboardObject.keyboard_device) {
        InitializeKeyboardObject(&KeyboardObject);
    }

    if (IOCTL == NF_KEYBOARD_EVENT) {
        PNF_KEYBOARD_REQUEST KeyboardRequest = (PNF_KEYBOARD_REQUEST)Irp->AssociatedIrp.SystemBuffer;
        if (KeyboardRequest && KeyboardObject.service_callback && KeyboardObject.keyboard_device) {
            ExAcquireFastMutex(&KeyboardMutex);
            KeyboardEvent(&KeyboardObject, KeyboardRequest->make_code, KeyboardRequest->flags);
            ExReleaseFastMutex(&KeyboardMutex);
            status = STATUS_SUCCESS;
            bytes_io = sizeof(NF_KEYBOARD_REQUEST);
        }
    }

    Irp->IoStatus.Status = status;
    Irp->IoStatus.Information = bytes_io;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return status;
}

NTSTATUS MajorPass(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    UNREFERENCED_PARAMETER(DeviceObject);
    Irp->IoStatus.Status = STATUS_SUCCESS;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

VOID Unload(PDRIVER_OBJECT DriverObject)
{
    CleanupDriverResources(DriverObject);
}

VOID InitializeDriverResources(VOID) {
    ExInitializeFastMutex(&KeyboardMutex);
    KeInitializeDpc(&KeyboardEventDpcObj, KeyboardEventDpcRoutine, NULL);
}

NTSTATUS DriverMain(
    _In_ PDRIVER_OBJECT  DriverObject,
    _In_ PUNICODE_STRING RegistryPath
)
{
    UNREFERENCED_PARAMETER(RegistryPath);
    NTSTATUS status;

    InitializeDriverResources();

    RtlInitUnicodeString(&Dev, L"\\Device\\HerzKbdInput");
    RtlInitUnicodeString(&Dos, L"\\DosDevices\\HerzKbdInput");

    status = IoCreateDevice(DriverObject, 0, &Dev, FILE_DEVICE_UNKNOWN, 0, FALSE, &DeviceObject);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    status = IoCreateSymbolicLink(&Dos, &Dev);
    if (!NT_SUCCESS(status)) {
        IoDeleteDevice(DeviceObject);
        return status;
    }

    for (ULONG i = 0; i < IRP_MJ_MAXIMUM_FUNCTION; i++) {
        DriverObject->MajorFunction[i] = MajorPass;
    }

    DriverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] = MajorHandle;
    DriverObject->DriverUnload = Unload;

    if (DeviceObject != NULL) {
        DeviceObject->Flags |= DO_BUFFERED_IO;
        DeviceObject->Flags &= ~DO_DEVICE_INITIALIZING;
    }

    return STATUS_SUCCESS;
}

NTSTATUS DriverEntry(
    _In_ PDRIVER_OBJECT  DriverObject,
    _In_ PUNICODE_STRING RegistryPath
)
{   
    UNREFERENCED_PARAMETER(DriverObject);
    UNREFERENCED_PARAMETER(RegistryPath);

    UNICODE_STRING DriverName;
    RtlInitUnicodeString(&DriverName, L"\\Driver\\HerzKbdInput");
    return IoCreateDriver(&DriverName, &DriverMain);
}

