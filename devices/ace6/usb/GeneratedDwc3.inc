// Generated from frozen Mu/EDK2 open sources. Licenses and hashes: usb/dwc3/.
#define BIT0 (1U << 0)
#define BIT1 (1U << 1)
#define BIT2 (1U << 2)
#define BIT3 (1U << 3)
#define BIT4 (1U << 4)
#define BIT5 (1U << 5)
#define BIT6 (1U << 6)
#define BIT7 (1U << 7)
#define BIT8 (1U << 8)
#define BIT9 (1U << 9)
#define BIT10 (1U << 10)
#define BIT11 (1U << 11)
#define BIT12 (1U << 12)
#define BIT13 (1U << 13)
#define BIT14 (1U << 14)
#define BIT15 (1U << 15)
#define BIT16 (1U << 16)
#define BIT17 (1U << 17)
#define BIT18 (1U << 18)
#define BIT19 (1U << 19)
#define BIT20 (1U << 20)
#define BIT21 (1U << 21)
#define BIT22 (1U << 22)
#define BIT23 (1U << 23)
#define BIT24 (1U << 24)
#define BIT25 (1U << 25)
#define BIT26 (1U << 26)
#define BIT27 (1U << 27)
#define BIT28 (1U << 28)
#define BIT29 (1U << 29)
#define BIT30 (1U << 30)
#define BIT31 (1U << 31)
#define BIT32 (1ULL << 32)
#define BIT33 (1ULL << 33)
#define BIT34 (1ULL << 34)
#define BIT35 (1ULL << 35)
#define BIT36 (1ULL << 36)
#define BIT37 (1ULL << 37)
#define BIT38 (1ULL << 38)
#define BIT39 (1ULL << 39)
#define BIT40 (1ULL << 40)
#define BIT41 (1ULL << 41)
#define BIT42 (1ULL << 42)
#define BIT43 (1ULL << 43)
#define BIT44 (1ULL << 44)
#define BIT45 (1ULL << 45)
#define BIT46 (1ULL << 46)
#define BIT47 (1ULL << 47)
#define BIT48 (1ULL << 48)
#define BIT49 (1ULL << 49)
#define BIT50 (1ULL << 50)
#define BIT51 (1ULL << 51)
#define BIT52 (1ULL << 52)
#define BIT53 (1ULL << 53)
#define BIT54 (1ULL << 54)
#define BIT55 (1ULL << 55)
#define BIT56 (1ULL << 56)
#define BIT57 (1ULL << 57)
#define BIT58 (1ULL << 58)
#define BIT59 (1ULL << 59)
#define BIT60 (1ULL << 60)
#define BIT61 (1ULL << 61)
#define BIT62 (1ULL << 62)
#define BIT63 (1ULL << 63)

// ---- Usb.h ----
/** @file
  Support for USB 2.0 standard.

  Copyright (c) 2006 - 2014, Intel Corporation. All rights reserved.<BR>
  Copyright (c) 2024, American Megatrends International LLC. All rights reserved.<BR>

  SPDX-License-Identifier: BSD-2-Clause-Patent

**/

//
// Subset of Class and Subclass definitions from USB Specs
//

//
// Usb mass storage class code
//
#define USB_MASS_STORE_CLASS  0x08

//
// Usb mass storage subclass code, specify the command set used.
//
#define USB_MASS_STORE_RBC    0x01   ///< Reduced Block Commands
#define USB_MASS_STORE_8020I  0x02   ///< SFF-8020i, typically a CD/DVD device
#define USB_MASS_STORE_QIC    0x03   ///< Typically a tape device
#define USB_MASS_STORE_UFI    0x04   ///< Typically a floppy disk driver device
#define USB_MASS_STORE_8070I  0x05   ///< SFF-8070i, typically a floppy disk driver device.
#define USB_MASS_STORE_SCSI   0x06   ///< SCSI transparent command set

//
// Usb mass storage protocol code, specify the transport protocol
//
#define USB_MASS_STORE_CBI0  0x00    ///< CBI protocol with command completion interrupt
#define USB_MASS_STORE_CBI1  0x01    ///< CBI protocol without command completion interrupt
#define USB_MASS_STORE_BOT   0x50    ///< Bulk-Only Transport

//
// Standard device request and request type
// USB 2.0 spec, Section 9.4
//
#define USB_DEV_GET_STATUS             0x00
#define USB_DEV_GET_STATUS_REQ_TYPE_D  0x80      // Receiver : Device
#define USB_DEV_GET_STATUS_REQ_TYPE_I  0x81      // Receiver : Interface
#define USB_DEV_GET_STATUS_REQ_TYPE_E  0x82      // Receiver : Endpoint

#define USB_DEV_CLEAR_FEATURE             0x01
#define USB_DEV_CLEAR_FEATURE_REQ_TYPE_D  0x00   // Receiver : Device
#define USB_DEV_CLEAR_FEATURE_REQ_TYPE_I  0x01   // Receiver : Interface
#define USB_DEV_CLEAR_FEATURE_REQ_TYPE_E  0x02   // Receiver : Endpoint

#define USB_DEV_SET_FEATURE             0x03
#define USB_DEV_SET_FEATURE_REQ_TYPE_D  0x00     // Receiver : Device
#define USB_DEV_SET_FEATURE_REQ_TYPE_I  0x01     // Receiver : Interface
#define USB_DEV_SET_FEATURE_REQ_TYPE_E  0x02     // Receiver : Endpoint

#define USB_DEV_SET_ADDRESS           0x05
#define USB_DEV_SET_ADDRESS_REQ_TYPE  0x00

#define USB_DEV_GET_DESCRIPTOR           0x06
#define USB_DEV_GET_DESCRIPTOR_REQ_TYPE  0x80

#define USB_DEV_SET_DESCRIPTOR           0x07
#define USB_DEV_SET_DESCRIPTOR_REQ_TYPE  0x00

#define USB_DEV_GET_CONFIGURATION           0x08
#define USB_DEV_GET_CONFIGURATION_REQ_TYPE  0x80

#define USB_DEV_SET_CONFIGURATION           0x09
#define USB_DEV_SET_CONFIGURATION_REQ_TYPE  0x00

#define USB_DEV_GET_INTERFACE           0x0A
#define USB_DEV_GET_INTERFACE_REQ_TYPE  0x81

#define USB_DEV_SET_INTERFACE           0x0B
#define USB_DEV_SET_INTERFACE_REQ_TYPE  0x01

#define USB_DEV_SYNCH_FRAME           0x0C
#define USB_DEV_SYNCH_FRAME_REQ_TYPE  0x82

//
// USB standard descriptors and request
//
#pragma pack(1)

///
/// Format of Setup Data for USB Device Requests
/// USB 2.0 spec, Section 9.3
///
typedef struct {
  UINT8     RequestType;
  UINT8     Request;
  UINT16    Value;
  UINT16    Index;
  UINT16    Length;
} USB_DEVICE_REQUEST;

///
/// Standard Device Descriptor
/// USB 2.0 spec, Section 9.6.1
///
typedef struct {
  UINT8     Length;
  UINT8     DescriptorType;
  UINT16    BcdUSB;
  UINT8     DeviceClass;
  UINT8     DeviceSubClass;
  UINT8     DeviceProtocol;
  UINT8     MaxPacketSize0;
  UINT16    IdVendor;
  UINT16    IdProduct;
  UINT16    BcdDevice;
  UINT8     StrManufacturer;
  UINT8     StrProduct;
  UINT8     StrSerialNumber;
  UINT8     NumConfigurations;
} USB_DEVICE_DESCRIPTOR;

///
/// Binary Device Object Store (BOS)
/// USB 3.0 spec, Section 9.6.2
///
typedef struct {
  UINT8     Length;
  UINT8     DescriptorType;
  UINT16    TotalLength;
  UINT8     NumDeviceCaps;
} USB_BOS_DESCRIPTOR;

typedef struct {
  UINT8    Length;
  UINT8    DescriptorType;
  UINT8    DevCapabilityType;
  UINT8    CapData[1];
} USB_DEV_CAP_DESCRIPTOR;

///
/// Standard Configuration Descriptor
/// USB 2.0 spec, Section 9.6.3
///
typedef struct {
  UINT8     Length;
  UINT8     DescriptorType;
  UINT16    TotalLength;
  UINT8     NumInterfaces;
  UINT8     ConfigurationValue;
  UINT8     Configuration;
  UINT8     Attributes;
  UINT8     MaxPower;
} USB_CONFIG_DESCRIPTOR;

///
/// Standard Interface Association Descriptor
/// USB 3.0 spec, Section 9.6.4
///
typedef struct {
  UINT8    Length;
  UINT8    DescriptorType;
  UINT8    FirstInterface;
  UINT8    InterfaceCount;
  UINT8    FunctionClass;
  UINT8    FunctionSubclass;
  UINT8    FunctionProtocol;
  UINT8    FunctionDescriptionStringIndex;
} USB_INTERFACE_ASSOCIATION_DESCRIPTOR;

///
/// Standard Interface Descriptor
/// USB 2.0 spec, Section 9.6.5
///
typedef struct {
  UINT8    Length;
  UINT8    DescriptorType;
  UINT8    InterfaceNumber;
  UINT8    AlternateSetting;
  UINT8    NumEndpoints;
  UINT8    InterfaceClass;
  UINT8    InterfaceSubClass;
  UINT8    InterfaceProtocol;
  UINT8    Interface;
} USB_INTERFACE_DESCRIPTOR;

///
/// Standard Endpoint Descriptor
/// USB 2.0 spec, Section 9.6.6
///
typedef struct {
  UINT8     Length;
  UINT8     DescriptorType;
  UINT8     EndpointAddress;
  UINT8     Attributes;
  UINT16    MaxPacketSize;
  UINT8     Interval;
} USB_ENDPOINT_DESCRIPTOR;

///
/// UNICODE String Descriptor
/// USB 2.0 spec, Section 9.6.7
///
typedef struct {
  UINT8     Length;
  UINT8     DescriptorType;
  CHAR16    String[1];
} EFI_USB_STRING_DESCRIPTOR;

#pragma pack()

typedef enum {
  //
  // USB request type
  //
  USB_REQ_TYPE_STANDARD = (0x00 << 5),
  USB_REQ_TYPE_CLASS    = (0x01 << 5),
  USB_REQ_TYPE_VENDOR   = (0x02 << 5),

  //
  // Standard control transfer request type, or the value
  // to fill in EFI_USB_DEVICE_REQUEST.Request
  //
  USB_REQ_GET_STATUS     = 0x00,
  USB_REQ_CLEAR_FEATURE  = 0x01,
  USB_REQ_SET_FEATURE    = 0x03,
  USB_REQ_SET_ADDRESS    = 0x05,
  USB_REQ_GET_DESCRIPTOR = 0x06,
  USB_REQ_SET_DESCRIPTOR = 0x07,
  USB_REQ_GET_CONFIG     = 0x08,
  USB_REQ_SET_CONFIG     = 0x09,
  USB_REQ_GET_INTERFACE  = 0x0A,
  USB_REQ_SET_INTERFACE  = 0x0B,
  USB_REQ_SYNCH_FRAME    = 0x0C,

  //
  // Usb control transfer target
  //
  USB_TARGET_DEVICE    = 0,
  USB_TARGET_INTERFACE = 0x01,
  USB_TARGET_ENDPOINT  = 0x02,
  USB_TARGET_OTHER     = 0x03,

  //
  // USB Descriptor types
  //
  USB_DESC_TYPE_DEVICE                = 0x01,
  USB_DESC_TYPE_CONFIG                = 0x02,
  USB_DESC_TYPE_STRING                = 0x03,
  USB_DESC_TYPE_INTERFACE             = 0x04,
  USB_DESC_TYPE_ENDPOINT              = 0x05,
  USB_DESC_TYPE_INTERFACE_ASSOCIATION = 0x0b,
  USB_DESC_TYPE_BOS                   = 0x0f,
  USB_DESC_TYPE_DEV_CAP               = 0x10,
  USB_DESC_TYPE_HID                   = 0x21,
  USB_DESC_TYPE_REPORT                = 0x22,
  USB_DESC_TYPE_CS_INTERFACE          = 0x24,
  USB_DESC_TYPE_CS_ENDPOINT           = 0x25,

  //
  // Device Capability Type Codes
  //
  USB_DEV_CAP_WIRELESS_USB    = 0x01,
  USB_DEV_CAP_USB20_EXTENSION = 0x02,
  USB_DEV_CAP_SUPPERSPEED_USB = 0x03,

  //
  // Features to be cleared by CLEAR_FEATURE requests
  //
  USB_FEATURE_ENDPOINT_HALT = 0,

  //
  // USB endpoint types: 00: control, 01: isochronous, 10: bulk, 11: interrupt
  //
  USB_ENDPOINT_CONTROL   = 0x00,
  USB_ENDPOINT_ISO       = 0x01,
  USB_ENDPOINT_BULK      = 0x02,
  USB_ENDPOINT_INTERRUPT = 0x03,

  USB_ENDPOINT_TYPE_MASK = 0x03,
  USB_ENDPOINT_DIR_IN    = 0x80,

  //
  // Use 200 ms to increase the error handling response time
  //
  EFI_USB_INTERRUPT_DELAY = 2000000
} USB_TYPES_DEFINITION;

//
// HID constants definition, see Device Class Definition
// for Human Interface Devices (HID) rev1.11
//

//
// HID standard GET_DESCRIPTOR request.
//
#define USB_HID_GET_DESCRIPTOR_REQ_TYPE  0x81

//
// HID specific requests.
//
#define USB_HID_CLASS_GET_REQ_TYPE  0xa1
#define USB_HID_CLASS_SET_REQ_TYPE  0x21

//
// HID report item format
//
#define HID_ITEM_FORMAT_SHORT  0
#define HID_ITEM_FORMAT_LONG   1

//
// Special tag indicating long items
//
#define HID_ITEM_TAG_LONG  15

//
// HID report descriptor item type (prefix bit 2,3)
//
#define HID_ITEM_TYPE_MAIN      0
#define HID_ITEM_TYPE_GLOBAL    1
#define HID_ITEM_TYPE_LOCAL     2
#define HID_ITEM_TYPE_RESERVED  3

//
// HID report descriptor main item tags
//
#define HID_MAIN_ITEM_TAG_INPUT             8
#define HID_MAIN_ITEM_TAG_OUTPUT            9
#define HID_MAIN_ITEM_TAG_FEATURE           11
#define HID_MAIN_ITEM_TAG_BEGIN_COLLECTION  10
#define HID_MAIN_ITEM_TAG_END_COLLECTION    12

//
// HID report descriptor main item contents
//
#define HID_MAIN_ITEM_CONSTANT       0x001
#define HID_MAIN_ITEM_VARIABLE       0x002
#define HID_MAIN_ITEM_RELATIVE       0x004
#define HID_MAIN_ITEM_WRAP           0x008
#define HID_MAIN_ITEM_NONLINEAR      0x010
#define HID_MAIN_ITEM_NO_PREFERRED   0x020
#define HID_MAIN_ITEM_NULL_STATE     0x040
#define HID_MAIN_ITEM_VOLATILE       0x080
#define HID_MAIN_ITEM_BUFFERED_BYTE  0x100

//
// HID report descriptor collection item types
//
#define HID_COLLECTION_PHYSICAL     0
#define HID_COLLECTION_APPLICATION  1
#define HID_COLLECTION_LOGICAL      2

//
// HID report descriptor global item tags
//
#define HID_GLOBAL_ITEM_TAG_USAGE_PAGE        0
#define HID_GLOBAL_ITEM_TAG_LOGICAL_MINIMUM   1
#define HID_GLOBAL_ITEM_TAG_LOGICAL_MAXIMUM   2
#define HID_GLOBAL_ITEM_TAG_PHYSICAL_MINIMUM  3
#define HID_GLOBAL_ITEM_TAG_PHYSICAL_MAXIMUM  4
#define HID_GLOBAL_ITEM_TAG_UNIT_EXPONENT     5
#define HID_GLOBAL_ITEM_TAG_UNIT              6
#define HID_GLOBAL_ITEM_TAG_REPORT_SIZE       7
#define HID_GLOBAL_ITEM_TAG_REPORT_ID         8
#define HID_GLOBAL_ITEM_TAG_REPORT_COUNT      9
#define HID_GLOBAL_ITEM_TAG_PUSH              10
#define HID_GLOBAL_ITEM_TAG_POP               11

//
// HID report descriptor local item tags
//
#define HID_LOCAL_ITEM_TAG_USAGE               0
#define HID_LOCAL_ITEM_TAG_USAGE_MINIMUM       1
#define HID_LOCAL_ITEM_TAG_USAGE_MAXIMUM       2
#define HID_LOCAL_ITEM_TAG_DESIGNATOR_INDEX    3
#define HID_LOCAL_ITEM_TAG_DESIGNATOR_MINIMUM  4
#define HID_LOCAL_ITEM_TAG_DESIGNATOR_MAXIMUM  5
#define HID_LOCAL_ITEM_TAG_STRING_INDEX        7
#define HID_LOCAL_ITEM_TAG_STRING_MINIMUM      8
#define HID_LOCAL_ITEM_TAG_STRING_MAXIMUM      9
#define HID_LOCAL_ITEM_TAG_DELIMITER           10

//
// HID report types
//
#define HID_INPUT_REPORT    1
#define HID_OUTPUT_REPORT   2
#define HID_FEATURE_REPORT  3

//
// HID class protocol request
//
#define EFI_USB_GET_REPORT_REQUEST    0x01
#define EFI_USB_GET_IDLE_REQUEST      0x02
#define EFI_USB_GET_PROTOCOL_REQUEST  0x03
#define EFI_USB_SET_REPORT_REQUEST    0x09
#define EFI_USB_SET_IDLE_REQUEST      0x0a
#define EFI_USB_SET_PROTOCOL_REQUEST  0x0b

#pragma pack(1)
///
/// Descriptor header for Report/Physical Descriptors
/// HID 1.1, section 6.2.1
///
typedef struct hid_class_descriptor {
  UINT8     DescriptorType;
  UINT16    DescriptorLength;
} EFI_USB_HID_CLASS_DESCRIPTOR;

///
/// The HID descriptor identifies the length and type
/// of subordinate descriptors for a device.
/// HID 1.1, section 6.2.1
///
typedef struct hid_descriptor {
  UINT8                           Length;
  UINT8                           DescriptorType;
  UINT16                          BcdHID;
  UINT8                           CountryCode;
  UINT8                           NumDescriptors;
  EFI_USB_HID_CLASS_DESCRIPTOR    HidClassDesc[1];
} EFI_USB_HID_DESCRIPTOR;

#pragma pack()

// ---- UsbIo.h ----
/** @file
  EFI Usb I/O Protocol as defined in UEFI specification.
  This protocol is used by code, typically drivers, running in the EFI
  boot services environment to access USB devices like USB keyboards,
  mice and mass storage devices. In particular, functions for managing devices
  on USB buses are defined here.

  Copyright (c) 2006 - 2018, Intel Corporation. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent

**/

//
// Global ID for the USB I/O Protocol
//
#define EFI_USB_IO_PROTOCOL_GUID \
  { \
    0x2B2F68D6, 0x0CD2, 0x44cf, {0x8E, 0x8B, 0xBB, 0xA2, 0x0B, 0x1B, 0x5B, 0x75 } \
  }

typedef struct _EFI_USB_IO_PROTOCOL EFI_USB_IO_PROTOCOL;

//
// Related Definition for EFI USB I/O protocol
//

//
// USB standard descriptors and request
//
typedef USB_DEVICE_REQUEST       EFI_USB_DEVICE_REQUEST;
typedef USB_DEVICE_DESCRIPTOR    EFI_USB_DEVICE_DESCRIPTOR;
typedef USB_CONFIG_DESCRIPTOR    EFI_USB_CONFIG_DESCRIPTOR;
typedef USB_BOS_DESCRIPTOR       EFI_USB_BOS_DESCRIPTOR;
typedef USB_DEV_CAP_DESCRIPTOR   EFI_USB_DEV_CAP_DESCRIPTOR;
typedef USB_INTERFACE_DESCRIPTOR EFI_USB_INTERFACE_DESCRIPTOR;
typedef USB_ENDPOINT_DESCRIPTOR  EFI_USB_ENDPOINT_DESCRIPTOR;

///
/// USB data transfer direction
///
typedef enum {
  EfiUsbDataIn,
  EfiUsbDataOut,
  EfiUsbNoData
} EFI_USB_DATA_DIRECTION;

//
// USB Transfer Results
//
#define EFI_USB_NOERROR         0x00
#define EFI_USB_ERR_NOTEXECUTE  0x01
#define EFI_USB_ERR_STALL       0x02
#define EFI_USB_ERR_BUFFER      0x04
#define EFI_USB_ERR_BABBLE      0x08
#define EFI_USB_ERR_NAK         0x10
#define EFI_USB_ERR_CRC         0x20
#define EFI_USB_ERR_TIMEOUT     0x40
#define EFI_USB_ERR_BITSTUFF    0x80
#define EFI_USB_ERR_SYSTEM      0x100

/**
  Async USB transfer callback routine.

  @param  Data                  Data received or sent via the USB Asynchronous Transfer, if the
                                transfer completed successfully.
  @param  DataLength            The length of Data received or sent via the Asynchronous
                                Transfer, if transfer successfully completes.
  @param  Context               Data passed from UsbAsyncInterruptTransfer() request.
  @param  Status                Indicates the result of the asynchronous transfer.

  @retval EFI_SUCCESS           The asynchronous USB transfer request has been successfully executed.
  @retval EFI_DEVICE_ERROR      The asynchronous USB transfer request failed.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_ASYNC_USB_TRANSFER_CALLBACK)(
  IN VOID         *Data,
  IN UINTN        DataLength,
  IN VOID         *Context,
  IN UINT32       Status
  );

//
// Prototype for EFI USB I/O protocol
//

/**
  This function is used to manage a USB device with a control transfer pipe. A control transfer is
  typically used to perform device initialization and configuration.

  @param  This                  A pointer to the EFI_USB_IO_PROTOCOL instance.
  @param  Request               A pointer to the USB device request that will be sent to the USB
                                device.
  @param  Direction             Indicates the data direction.
  @param  Timeout               Indicating the transfer should be completed within this time frame.
                                The units are in milliseconds.
  @param  Data                  A pointer to the buffer of data that will be transmitted to USB
                                device or received from USB device.
  @param  DataLength            The size, in bytes, of the data buffer specified by Data.
  @param  Status                A pointer to the result of the USB transfer.

  @retval EFI_SUCCESS           The control transfer has been successfully executed.
  @retval EFI_DEVICE_ERROR      The transfer failed. The transfer status is returned in Status.
  @retval EFI_INVALID_PARAMETER One or more parameters are invalid.
  @retval EFI_OUT_OF_RESOURCES  The request could not be completed due to a lack of resources.
  @retval EFI_TIMEOUT           The control transfer fails due to timeout.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USB_IO_CONTROL_TRANSFER)(
  IN EFI_USB_IO_PROTOCOL                        *This,
  IN EFI_USB_DEVICE_REQUEST                     *Request,
  IN EFI_USB_DATA_DIRECTION                     Direction,
  IN UINT32                                     Timeout,
  IN OUT VOID                                   *Data OPTIONAL,
  IN UINTN                                      DataLength  OPTIONAL,
  OUT UINT32                                    *Status
  );

/**
  This function is used to manage a USB device with the bulk transfer pipe. Bulk Transfers are
  typically used to transfer large amounts of data to/from USB devices.

  @param  This                  A pointer to the EFI_USB_IO_PROTOCOL instance.
  @param  DeviceEndpoint        The destination USB device endpoint to which the
                                device request is being sent. DeviceEndpoint must
                                be between 0x01 and 0x0F or between 0x81 and 0x8F,
                                otherwise EFI_INVALID_PARAMETER is returned. If
                                the endpoint is not a BULK endpoint, EFI_INVALID_PARAMETER
                                is returned. The MSB of this parameter indicates
                                the endpoint direction. The number "1" stands for
                                an IN endpoint, and "0" stands for an OUT endpoint.
  @param  Data                  A pointer to the buffer of data that will be transmitted to USB
                                device or received from USB device.
  @param  DataLength            The size, in bytes, of the data buffer specified by Data.
                                On input, the size, in bytes, of the data buffer specified by Data.
                                On output, the number of bytes that were actually transferred.
  @param  Timeout               Indicating the transfer should be completed within this time frame.
                                The units are in milliseconds. If Timeout is 0, then the
                                caller must wait for the function to be completed until
                                EFI_SUCCESS or EFI_DEVICE_ERROR is returned.
  @param  Status                This parameter indicates the USB transfer status.

  @retval EFI_SUCCESS           The bulk transfer has been successfully executed.
  @retval EFI_DEVICE_ERROR      The transfer failed. The transfer status is returned in Status.
  @retval EFI_INVALID_PARAMETER One or more parameters are invalid.
  @retval EFI_OUT_OF_RESOURCES  The request could not be submitted due to a lack of resources.
  @retval EFI_TIMEOUT           The control transfer fails due to timeout.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USB_IO_BULK_TRANSFER)(
  IN EFI_USB_IO_PROTOCOL            *This,
  IN UINT8                          DeviceEndpoint,
  IN OUT VOID                       *Data,
  IN OUT UINTN                      *DataLength,
  IN UINTN                          Timeout,
  OUT UINT32                        *Status
  );

/**
  This function is used to manage a USB device with an interrupt transfer pipe. An Asynchronous
  Interrupt Transfer is typically used to query a device's status at a fixed rate. For example,
  keyboard, mouse, and hub devices use this type of transfer to query their interrupt endpoints at
  a fixed rate.

  @param  This                  A pointer to the EFI_USB_IO_PROTOCOL instance.
  @param  DeviceEndpoint        The destination USB device endpoint to which the
                                device request is being sent. DeviceEndpoint must
                                be between 0x01 and 0x0F or between 0x81 and 0x8F,
                                otherwise EFI_INVALID_PARAMETER is returned. If
                                the endpoint is not a BULK endpoint, EFI_INVALID_PARAMETER
                                is returned. The MSB of this parameter indicates
                                the endpoint direction. The number "1" stands for
                                an IN endpoint, and "0" stands for an OUT endpoint.
  @param  IsNewTransfer         If TRUE, a new transfer will be submitted to USB controller. If
                                FALSE, the interrupt transfer is deleted from the device's interrupt
                                transfer queue.
  @param  PollingInterval       Indicates the periodic rate, in milliseconds, that the transfer is to be
                                executed.This parameter is required when IsNewTransfer is TRUE. The
                                value must be between 1 to 255, otherwise EFI_INVALID_PARAMETER is returned.
                                The units are in milliseconds.
  @param  DataLength            Specifies the length, in bytes, of the data to be received from the
                                USB device. This parameter is only required when IsNewTransfer is TRUE.
  @param  InterruptCallback     The Callback function. This function is called if the asynchronous
                                interrupt transfer is completed. This parameter is required
                                when IsNewTransfer is TRUE.
  @param  Context               Data passed to the InterruptCallback function. This is an optional
                                parameter and may be NULL.

  @retval EFI_SUCCESS           The asynchronous USB transfer request transfer has been successfully executed.
  @retval EFI_DEVICE_ERROR      The asynchronous USB transfer request failed.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USB_IO_ASYNC_INTERRUPT_TRANSFER)(
  IN EFI_USB_IO_PROTOCOL                                 *This,
  IN UINT8                                               DeviceEndpoint,
  IN BOOLEAN                                             IsNewTransfer,
  IN UINTN                                               PollingInterval    OPTIONAL,
  IN UINTN                                               DataLength         OPTIONAL,
  IN EFI_ASYNC_USB_TRANSFER_CALLBACK                     InterruptCallBack  OPTIONAL,
  IN VOID                                                *Context OPTIONAL
  );

/**
  This function is used to manage a USB device with an interrupt transfer pipe.

  @param  This                  A pointer to the EFI_USB_IO_PROTOCOL instance.
  @param  DeviceEndpoint        The destination USB device endpoint to which the
                                device request is being sent. DeviceEndpoint must
                                be between 0x01 and 0x0F or between 0x81 and 0x8F,
                                otherwise EFI_INVALID_PARAMETER is returned. If
                                the endpoint is not a BULK endpoint, EFI_INVALID_PARAMETER
                                is returned. The MSB of this parameter indicates
                                the endpoint direction. The number "1" stands for
                                an IN endpoint, and "0" stands for an OUT endpoint.
  @param  Data                  A pointer to the buffer of data that will be transmitted to USB
                                device or received from USB device.
  @param  DataLength            On input, then size, in bytes, of the buffer Data. On output, the
                                amount of data actually transferred.
  @param  Timeout               The time out, in seconds, for this transfer. If Timeout is 0,
                                then the caller must wait for the function to be completed
                                until EFI_SUCCESS or EFI_DEVICE_ERROR is returned. If the
                                transfer is not completed in this time frame, then EFI_TIMEOUT is returned.
  @param  Status                This parameter indicates the USB transfer status.

  @retval EFI_SUCCESS           The sync interrupt transfer has been successfully executed.
  @retval EFI_INVALID_PARAMETER One or more parameters are invalid.
  @retval EFI_DEVICE_ERROR      The sync interrupt transfer request failed.
  @retval EFI_OUT_OF_RESOURCES  The request could not be submitted due to a lack of resources.
  @retval EFI_TIMEOUT           The transfer fails due to timeout.
**/
typedef
EFI_STATUS
(EFIAPI *EFI_USB_IO_SYNC_INTERRUPT_TRANSFER)(
  IN EFI_USB_IO_PROTOCOL            *This,
  IN     UINT8                      DeviceEndpoint,
  IN OUT VOID                       *Data,
  IN OUT UINTN                      *DataLength,
  IN     UINTN                      Timeout,
  OUT    UINT32                     *Status
  );

/**
  This function is used to manage a USB device with an isochronous transfer pipe. An Isochronous
  transfer is typically used to transfer streaming data.

  @param  This                  A pointer to the EFI_USB_IO_PROTOCOL instance.
  @param  DeviceEndpoint        The destination USB device endpoint to which the
                                device request is being sent. DeviceEndpoint must
                                be between 0x01 and 0x0F or between 0x81 and 0x8F,
                                otherwise EFI_INVALID_PARAMETER is returned. If
                                the endpoint is not a BULK endpoint, EFI_INVALID_PARAMETER
                                is returned. The MSB of this parameter indicates
                                the endpoint direction. The number "1" stands for
                                an IN endpoint, and "0" stands for an OUT endpoint.
  @param  Data                  A pointer to the buffer of data that will be transmitted to USB
                                device or received from USB device.
  @param  DataLength            The size, in bytes, of the data buffer specified by Data.
  @param  Status                This parameter indicates the USB transfer status.

  @retval EFI_SUCCESS           The isochronous transfer has been successfully executed.
  @retval EFI_INVALID_PARAMETER The parameter DeviceEndpoint is not valid.
  @retval EFI_DEVICE_ERROR      The transfer failed due to the reason other than timeout, The error status
                                is returned in Status.
  @retval EFI_OUT_OF_RESOURCES  The request could not be submitted due to a lack of resources.
  @retval EFI_TIMEOUT           The transfer fails due to timeout.
**/
typedef
EFI_STATUS
(EFIAPI *EFI_USB_IO_ISOCHRONOUS_TRANSFER)(
  IN EFI_USB_IO_PROTOCOL            *This,
  IN     UINT8                      DeviceEndpoint,
  IN OUT VOID                       *Data,
  IN     UINTN                      DataLength,
  OUT    UINT32                     *Status
  );

/**
  This function is used to manage a USB device with an isochronous transfer pipe. An Isochronous
  transfer is typically used to transfer streaming data.

  @param  This                  A pointer to the EFI_USB_IO_PROTOCOL instance.
  @param  DeviceEndpoint        The destination USB device endpoint to which the
                                device request is being sent. DeviceEndpoint must
                                be between 0x01 and 0x0F or between 0x81 and 0x8F,
                                otherwise EFI_INVALID_PARAMETER is returned. If
                                the endpoint is not a BULK endpoint, EFI_INVALID_PARAMETER
                                is returned. The MSB of this parameter indicates
                                the endpoint direction. The number "1" stands for
                                an IN endpoint, and "0" stands for an OUT endpoint.
  @param  Data                  A pointer to the buffer of data that will be transmitted to USB
                                device or received from USB device.
  @param  DataLength            The size, in bytes, of the data buffer specified by Data.
                                This is an optional parameter and may be NULL.
  @param  IsochronousCallback   The IsochronousCallback() function.This function is
                                called if the requested isochronous transfer is completed.
  @param  Context               Data passed to the IsochronousCallback() function.

  @retval EFI_SUCCESS           The asynchronous isochronous transfer has been successfully submitted
                                to the system.
  @retval EFI_INVALID_PARAMETER The parameter DeviceEndpoint is not valid.
  @retval EFI_OUT_OF_RESOURCES  The request could not be submitted due to a lack of resources.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USB_IO_ASYNC_ISOCHRONOUS_TRANSFER)(
  IN EFI_USB_IO_PROTOCOL              *This,
  IN UINT8                            DeviceEndpoint,
  IN OUT VOID                         *Data,
  IN     UINTN                        DataLength,
  IN EFI_ASYNC_USB_TRANSFER_CALLBACK  IsochronousCallBack,
  IN VOID                             *Context OPTIONAL
  );

/**
  Resets and reconfigures the USB controller. This function will work for all USB devices except
  USB Hub Controllers.

  @param  This                  A pointer to the EFI_USB_IO_PROTOCOL instance.

  @retval EFI_SUCCESS           The USB controller was reset.
  @retval EFI_INVALID_PARAMETER If the controller specified by This is a USB hub.
  @retval EFI_DEVICE_ERROR      An error occurred during the reconfiguration process.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USB_IO_PORT_RESET)(
  IN EFI_USB_IO_PROTOCOL    *This
  );

/**
  Retrieves the USB Device Descriptor.

  @param  This                  A pointer to the EFI_USB_IO_PROTOCOL instance.
  @param  DeviceDescriptor      A pointer to the caller allocated USB Device Descriptor.

  @retval EFI_SUCCESS           The device descriptor was retrieved successfully.
  @retval EFI_INVALID_PARAMETER DeviceDescriptor is NULL.
  @retval EFI_NOT_FOUND         The device descriptor was not found. The device may not be configured.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USB_IO_GET_DEVICE_DESCRIPTOR)(
  IN EFI_USB_IO_PROTOCOL            *This,
  OUT EFI_USB_DEVICE_DESCRIPTOR     *DeviceDescriptor
  );

/**
  Retrieves the USB Device Descriptor.

  @param  This                    A pointer to the EFI_USB_IO_PROTOCOL instance.
  @param  ConfigurationDescriptor A pointer to the caller allocated USB Active Configuration
                                  Descriptor.
  @retval EFI_SUCCESS             The active configuration descriptor was retrieved successfully.
  @retval EFI_INVALID_PARAMETER   ConfigurationDescriptor is NULL.
  @retval EFI_NOT_FOUND           An active configuration descriptor cannot be found. The device may not
                                  be configured.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USB_IO_GET_CONFIG_DESCRIPTOR)(
  IN EFI_USB_IO_PROTOCOL            *This,
  OUT EFI_USB_CONFIG_DESCRIPTOR     *ConfigurationDescriptor
  );

/**
  Retrieves the Interface Descriptor for a USB Device Controller. As stated earlier, an interface
  within a USB device is equivalently to a USB Controller within the current configuration.

  @param  This                    A pointer to the EFI_USB_IO_PROTOCOL instance.
  @param  InterfaceDescriptor     A pointer to the caller allocated USB Interface Descriptor within
                                  the configuration setting.
  @retval EFI_SUCCESS             The interface descriptor retrieved successfully.
  @retval EFI_INVALID_PARAMETER   InterfaceDescriptor is NULL.
  @retval EFI_NOT_FOUND           The interface descriptor cannot be found. The device may not be
                                  correctly configured.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USB_IO_GET_INTERFACE_DESCRIPTOR)(
  IN EFI_USB_IO_PROTOCOL            *This,
  OUT EFI_USB_INTERFACE_DESCRIPTOR  *InterfaceDescriptor
  );

/**
  Retrieves an Endpoint Descriptor within a USB Controller.

  @param  This                    A pointer to the EFI_USB_IO_PROTOCOL instance.
  @param  EndpointIndex           Indicates which endpoint descriptor to retrieve.
  @param  EndpointDescriptor      A pointer to the caller allocated USB Endpoint Descriptor of
                                  a USB controller.

  @retval EFI_SUCCESS             The endpoint descriptor was retrieved successfully.
  @retval EFI_INVALID_PARAMETER   One or more parameters are invalid.
  @retval EFI_NOT_FOUND           The endpoint descriptor cannot be found. The device may not be
                                  correctly configured.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USB_IO_GET_ENDPOINT_DESCRIPTOR)(
  IN EFI_USB_IO_PROTOCOL            *This,
  IN  UINT8                         EndpointIndex,
  OUT EFI_USB_ENDPOINT_DESCRIPTOR   *EndpointDescriptor
  );

/**
  Retrieves a string stored in a USB Device.

  @param  This                    A pointer to the EFI_USB_IO_PROTOCOL instance.
  @param  LangID                  The Language ID for the string being retrieved.
  @param  StringID                The ID of the string being retrieved.
  @param  String                  A pointer to a buffer allocated by this function with
                                  AllocatePool() to store the string.If this function
                                  returns EFI_SUCCESS, it stores the string the caller
                                  wants to get. The caller should release the string
                                  buffer with FreePool() after the string is not used any more.

  @retval EFI_SUCCESS             The string was retrieved successfully.
  @retval EFI_NOT_FOUND           The string specified by LangID and StringID was not found.
  @retval EFI_OUT_OF_RESOURCES    There are not enough resources to allocate the return buffer String.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USB_IO_GET_STRING_DESCRIPTOR)(
  IN EFI_USB_IO_PROTOCOL            *This,
  IN  UINT16                        LangID,
  IN  UINT8                         StringID,
  OUT CHAR16                        **String
  );

/**
  Retrieves all the language ID codes that the USB device supports.

  @param  This                    A pointer to the EFI_USB_IO_PROTOCOL instance.
  @param  LangIDTable             Language ID for the string the caller wants to get.
                                  This is a 16-bit ID defined by Microsoft. This
                                  buffer pointer is allocated and maintained by
                                  the USB Bus Driver, the caller should not modify
                                  its contents.
  @param  TableSize               The size, in bytes, of the table LangIDTable.

  @retval EFI_SUCCESS             The support languages were retrieved successfully.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USB_IO_GET_SUPPORTED_LANGUAGE)(
  IN EFI_USB_IO_PROTOCOL            *This,
  OUT UINT16                        **LangIDTable,
  OUT UINT16                        *TableSize
  );

///
/// The EFI_USB_IO_PROTOCOL provides four basic transfers types described
/// in the USB 1.1 Specification. These include control transfer, interrupt
/// transfer, bulk transfer and isochronous transfer. The EFI_USB_IO_PROTOCOL
/// also provides some basic USB device/controller management and configuration
/// interfaces. A USB device driver uses the services of this protocol to manage USB devices.
///
struct _EFI_USB_IO_PROTOCOL {
  //
  // IO transfer
  //
  EFI_USB_IO_CONTROL_TRANSFER              UsbControlTransfer;
  EFI_USB_IO_BULK_TRANSFER                 UsbBulkTransfer;
  EFI_USB_IO_ASYNC_INTERRUPT_TRANSFER      UsbAsyncInterruptTransfer;
  EFI_USB_IO_SYNC_INTERRUPT_TRANSFER       UsbSyncInterruptTransfer;
  EFI_USB_IO_ISOCHRONOUS_TRANSFER          UsbIsochronousTransfer;
  EFI_USB_IO_ASYNC_ISOCHRONOUS_TRANSFER    UsbAsyncIsochronousTransfer;

  //
  // Common device request
  //
  EFI_USB_IO_GET_DEVICE_DESCRIPTOR         UsbGetDeviceDescriptor;
  EFI_USB_IO_GET_CONFIG_DESCRIPTOR         UsbGetConfigDescriptor;
  EFI_USB_IO_GET_INTERFACE_DESCRIPTOR      UsbGetInterfaceDescriptor;
  EFI_USB_IO_GET_ENDPOINT_DESCRIPTOR       UsbGetEndpointDescriptor;
  EFI_USB_IO_GET_STRING_DESCRIPTOR         UsbGetStringDescriptor;
  EFI_USB_IO_GET_SUPPORTED_LANGUAGE        UsbGetSupportedLanguages;

  //
  // Reset controller's parent port
  //
  EFI_USB_IO_PORT_RESET                    UsbPortReset;
};

extern EFI_GUID  gEfiUsbIoProtocolGuid;

// ---- UsbFunctionIo.h ----
/** @file
  The USB Function Protocol provides an I/O abstraction for a USB Controller
  operating in Function mode (also commonly referred to as Device, Peripheral,
  or Target mode) and the mechanisms by which the USB Function can communicate
  with the USB Host. It is used by other UEFI drivers or applications to
  perform data transactions and basic USB controller management over a USB
  Function port.

  This simple protocol only supports USB 2.0 bulk transfers on systems with a
  single configuration and a single interface. It does not support isochronous
  or interrupt transfers, alternate interfaces, or USB 3.0 functionality.
  Future revisions of this protocol may support these or additional features.

  Copyright (c) 2015 - 2018, Intel Corporation. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent

  @par Revision Reference:
  This Protocol was introduced in UEFI Specification 2.5.

**/

#define EFI_USBFN_IO_PROTOCOL_GUID \
    { \
      0x32d2963a, 0xfe5d, 0x4f30, {0xb6, 0x33, 0x6e, 0x5d, 0xc5, 0x58, 0x3, 0xcc} \
    }

typedef struct _EFI_USBFN_IO_PROTOCOL EFI_USBFN_IO_PROTOCOL;

#define EFI_USBFN_IO_PROTOCOL_REVISION  0x00010001

typedef enum _EFI_USBFN_PORT_TYPE {
  EfiUsbUnknownPort = 0,
  EfiUsbStandardDownstreamPort,
  EfiUsbChargingDownstreamPort,
  EfiUsbDedicatedChargingPort,
  EfiUsbInvalidDedicatedChargingPort
} EFI_USBFN_PORT_TYPE;

typedef struct {
  EFI_USB_INTERFACE_DESCRIPTOR    *InterfaceDescriptor;
  EFI_USB_ENDPOINT_DESCRIPTOR     **EndpointDescriptorTable;
} EFI_USB_INTERFACE_INFO;

typedef struct {
  EFI_USB_CONFIG_DESCRIPTOR    *ConfigDescriptor;
  EFI_USB_INTERFACE_INFO       **InterfaceInfoTable;
} EFI_USB_CONFIG_INFO;

typedef struct {
  EFI_USB_DEVICE_DESCRIPTOR    *DeviceDescriptor;
  EFI_USB_CONFIG_INFO          **ConfigInfoTable;
} EFI_USB_DEVICE_INFO;

typedef enum _EFI_USB_ENDPOINT_TYPE {
  UsbEndpointControl = 0x00,
  // UsbEndpointIsochronous = 0x01,
  UsbEndpointBulk = 0x02,
  // UsbEndpointInterrupt = 0x03
} EFI_USB_ENDPOINT_TYPE;

typedef enum _EFI_USBFN_DEVICE_INFO_ID {
  EfiUsbDeviceInfoUnknown = 0,
  EfiUsbDeviceInfoSerialNumber,
  EfiUsbDeviceInfoManufacturerName,
  EfiUsbDeviceInfoProductName
} EFI_USBFN_DEVICE_INFO_ID;

typedef enum _EFI_USBFN_ENDPOINT_DIRECTION {
  EfiUsbEndpointDirectionHostOut = 0,
  EfiUsbEndpointDirectionHostIn,
  EfiUsbEndpointDirectionDeviceTx = EfiUsbEndpointDirectionHostIn,
  EfiUsbEndpointDirectionDeviceRx = EfiUsbEndpointDirectionHostOut
} EFI_USBFN_ENDPOINT_DIRECTION;

typedef enum _EFI_USBFN_MESSAGE {
  //
  // Nothing
  //
  EfiUsbMsgNone = 0,
  //
  // SETUP packet is received, returned Buffer contains
  // EFI_USB_DEVICE_REQUEST struct
  //
  EfiUsbMsgSetupPacket,
  //
  // Indicates that some of the requested data has been received from the
  // host. It is the responsibility of the class driver to determine if it
  // needs to wait for any remaining data. Returned Buffer contains
  // EFI_USBFN_TRANSFER_RESULT struct containing endpoint number, transfer
  // status and count of bytes received.
  //
  EfiUsbMsgEndpointStatusChangedRx,
  //
  // Indicates that some of the requested data has been transmitted to the
  // host. It is the responsibility of the class driver to determine if any
  // remaining data needs to be resent. Returned Buffer contains
  // EFI_USBFN_TRANSFER_RESULT struct containing endpoint number, transfer
  // status and count of bytes sent.
  //
  EfiUsbMsgEndpointStatusChangedTx,
  //
  // DETACH bus event signaled
  //
  EfiUsbMsgBusEventDetach,
  //
  // ATTACH bus event signaled
  //
  EfiUsbMsgBusEventAttach,
  //
  // RESET bus event signaled
  //
  EfiUsbMsgBusEventReset,
  //
  // SUSPEND bus event signaled
  //
  EfiUsbMsgBusEventSuspend,
  //
  // RESUME bus event signaled
  //
  EfiUsbMsgBusEventResume,
  //
  // Bus speed updated, returned buffer indicated bus speed using
  // following enumeration named EFI_USB_BUS_SPEED
  //
  EfiUsbMsgBusEventSpeed
} EFI_USBFN_MESSAGE;

typedef enum _EFI_USBFN_TRANSFER_STATUS {
  UsbTransferStatusUnknown = 0,
  UsbTransferStatusComplete,
  UsbTransferStatusAborted,
  UsbTransferStatusActive,
  UsbTransferStatusNone
} EFI_USBFN_TRANSFER_STATUS;

typedef struct _EFI_USBFN_TRANSFER_RESULT {
  UINTN                           BytesTransferred;
  EFI_USBFN_TRANSFER_STATUS       TransferStatus;
  UINT8                           EndpointIndex;
  EFI_USBFN_ENDPOINT_DIRECTION    Direction;
  VOID                            *Buffer;
} EFI_USBFN_TRANSFER_RESULT;

typedef enum _EFI_USB_BUS_SPEED {
  UsbBusSpeedUnknown = 0,
  UsbBusSpeedLow,
  UsbBusSpeedFull,
  UsbBusSpeedHigh,
  UsbBusSpeedSuper,
  UsbBusSpeedMaximum = UsbBusSpeedSuper
} EFI_USB_BUS_SPEED;

typedef union _EFI_USBFN_MESSAGE_PAYLOAD {
  EFI_USB_DEVICE_REQUEST       udr;
  EFI_USBFN_TRANSFER_RESULT    utr;
  EFI_USB_BUS_SPEED            ubs;
} EFI_USBFN_MESSAGE_PAYLOAD;

typedef enum _EFI_USBFN_POLICY_TYPE {
  EfiUsbPolicyUndefined = 0,
  EfiUsbPolicyMaxTransactionSize,
  EfiUsbPolicyZeroLengthTerminationSupport,
  EfiUsbPolicyZeroLengthTermination
} EFI_USBFN_POLICY_TYPE;

/**
  Returns information about what USB port type was attached.

  @param[in]  This              A pointer to the EFI_USBFN_IO_PROTOCOL instance.
  @param[out] PortType          Returns the USB port type.

  @retval EFI_SUCCESS           The function returned successfully.
  @retval EFI_INVALID_PARAMETER A parameter is invalid.
  @retval EFI_DEVICE_ERROR      The physical device reported an error.
  @retval EFI_NOT_READY         The physical device is busy or not ready to
                                process this request or there is no USB port
                                attached to the device.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USBFN_IO_DETECT_PORT)(
  IN     EFI_USBFN_IO_PROTOCOL         *This,
  OUT EFI_USBFN_PORT_TYPE           *PortType
  );

/**
  Configures endpoints based on supplied device and configuration descriptors.

  Assuming that the hardware has already been initialized, this function configures
  the endpoints using the device information supplied by DeviceInfo, activates the
  port, and starts receiving USB events.

  This function must ignore the bMaxPacketSize0field of the Standard Device Descriptor
  and the wMaxPacketSize field of the Standard Endpoint Descriptor that are made
  available through DeviceInfo.

  @param[in]  This              A pointer to the EFI_USBFN_IO_PROTOCOL instance.
  @param[out] DeviceInfo        A pointer to EFI_USBFN_DEVICE_INFO instance.

  @retval EFI_SUCCESS           The function returned successfully.
  @retval EFI_INVALID_PARAMETER A parameter is invalid.
  @retval EFI_DEVICE_ERROR      The physical device reported an error.
  @retval EFI_NOT_READY         The physical device is busy or not ready to process
                                this request.
  @retval EFI_OUT_OF_RESOURCES  The request could not be completed due to lack of
                                resources.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USBFN_IO_CONFIGURE_ENABLE_ENDPOINTS)(
  IN     EFI_USBFN_IO_PROTOCOL         *This,
  OUT EFI_USB_DEVICE_INFO           *DeviceInfo
  );

/**
  Returns the maximum packet size of the specified endpoint type for the supplied
  bus speed.

  If the BusSpeed is UsbBusSpeedUnknown, the maximum speed the underlying controller
  supports is assumed.

  This protocol currently does not support isochronous or interrupt transfers. Future
  revisions of this protocol may eventually support it.

  @param[in]  This              A pointer to the EFI_USBFN_IO_PROTOCOLinstance.
  @param[in]  EndpointType      Endpoint type as defined as EFI_USB_ENDPOINT_TYPE.
  @param[in]  BusSpeed          Bus speed as defined as EFI_USB_BUS_SPEED.
  @param[out] MaxPacketSize     The maximum packet size, in bytes, of the specified
                                endpoint type.

  @retval EFI_SUCCESS           The function returned successfully.
  @retval EFI_INVALID_PARAMETER A parameter is invalid.
  @retval EFI_DEVICE_ERROR      The physical device reported an error.
  @retval EFI_NOT_READY         The physical device is busy or not ready to process
                                this request.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USBFN_IO_GET_ENDPOINT_MAXPACKET_SIZE)(
  IN     EFI_USBFN_IO_PROTOCOL         *This,
  IN     EFI_USB_ENDPOINT_TYPE         EndpointType,
  IN     EFI_USB_BUS_SPEED             BusSpeed,
  OUT UINT16                        *MaxPacketSize
  );

/**
  Returns device specific information based on the supplied identifier as a Unicode string.

  If the supplied Buffer isn't large enough, or is NULL, the method fails with
  EFI_BUFFER_TOO_SMALL and the required size is returned through BufferSize. All returned
  strings are in Unicode format.

  An Id of EfiUsbDeviceInfoUnknown is treated as an invalid parameter.

  @param[in]  This              A pointer to the EFI_USBFN_IO_PROTOCOLinstance.
  @param[in]  Id                The requested information id.


  @param[in]  BufferSize        On input, the size of the Buffer in bytes. On output, the
                                amount of data returned in Buffer in bytes.
  @param[out] Buffer            A pointer to a buffer to returnthe requested information
                                as a Unicode string.

  @retval EFI_SUCCESS           The function returned successfully.
  @retval EFI_INVALID_PARAMETER One or more of the following conditions is TRUE:
                                BufferSize is NULL.
                                *BufferSize is not 0 and Buffer is NULL.
                                Id in invalid.
  @retval EFI_DEVICE_ERROR      The physical device reported an error.
  @retval EFI_BUFFER_TOO_SMALL  The buffer is too small to hold the buffer.
                                *BufferSize has been updated with the size needed to hold the request string.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USBFN_IO_GET_DEVICE_INFO)(
  IN     EFI_USBFN_IO_PROTOCOL         *This,
  IN     EFI_USBFN_DEVICE_INFO_ID      Id,
  IN OUT UINTN                         *BufferSize,
  OUT VOID                          *Buffer OPTIONAL
  );

/**
  Returns the vendor-id and product-id of the device.

  @param[in]  This              A pointer to the EFI_USBFN_IO_PROTOCOL instance.
  @param[out] Vid               Returned vendor-id of the device.
  @param[out] Pid               Returned product-id of the device.

  @retval EFI_SUCCESS           The function returned successfully.
  @retval EFI_INVALID_PARAMETER A parameter is invalid.
  @retval EFI_NOT_FOUND         Unable to return the vendor-id or the product-id.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USBFN_IO_GET_VENDOR_ID_PRODUCT_ID)(
  IN     EFI_USBFN_IO_PROTOCOL         *This,
  OUT UINT16                        *Vid,
  OUT UINT16                        *Pid
  );

/**
  Aborts the transfer on the specified endpoint.

  This function should fail with EFI_INVALID_PARAMETER if the specified direction
  is incorrect for the endpoint.

  @param[in]  This              A pointer to the EFI_USBFN_IO_PROTOCOL instance.
  @param[in]  EndpointIndex     Indicates the endpoint on which the ongoing transfer
                                needs to be canceled.
  @param[in]  Direction         Direction of the endpoint.

  @retval EFI_SUCCESS           The function returned successfully.
  @retval EFI_INVALID_PARAMETER A parameter is invalid.
  @retval EFI_DEVICE_ERROR      The physical device reported an error.
  @retval EFI_NOT_READY         The physical device is busy or not ready to process
                                this request.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USBFN_IO_ABORT_TRANSFER)(
  IN  EFI_USBFN_IO_PROTOCOL            *This,
  IN  UINT8                            EndpointIndex,
  IN  EFI_USBFN_ENDPOINT_DIRECTION     Direction
  );

/**
  Returns the stall state on the specified endpoint.

  This function should fail with EFI_INVALID_PARAMETER if the specified direction
  is incorrect for the endpoint.

  @param[in]      This          A pointer to the EFI_USBFN_IO_PROTOCOL instance.
  @param[in]      EndpointIndex Indicates the endpoint.
  @param[in]      Direction     Direction of the endpoint.
  @param[in, out] State         Boolean, true value indicates that the endpoint
                                is in a stalled state, false otherwise.

  @retval EFI_SUCCESS           The function returned successfully.
  @retval EFI_INVALID_PARAMETER A parameter is invalid.
  @retval EFI_DEVICE_ERROR      The physical device reported an error.
  @retval EFI_NOT_READY         The physical device is busy or not ready to process
                                this request.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USBFN_IO_GET_ENDPOINT_STALL_STATE)(
  IN     EFI_USBFN_IO_PROTOCOL         *This,
  IN     UINT8                         EndpointIndex,
  IN     EFI_USBFN_ENDPOINT_DIRECTION  Direction,
  IN OUT BOOLEAN                       *State
  );

/**
  Sets or clears the stall state on the specified endpoint.

  This function should fail with EFI_INVALID_PARAMETER if the specified direction
  is incorrect for the endpoint.

  @param[in]  This              A pointer to the EFI_USBFN_IO_PROTOCOL instance.
  @param[in]  EndpointIndex     Indicates the endpoint.
  @param[in]  Direction         Direction of the endpoint.
  @param[in]  State             Requested stall state on the specified endpoint.
                                True value causes the endpoint to stall; false
                                value clears an existing stall.

  @retval EFI_SUCCESS           The function returned successfully.
  @retval EFI_INVALID_PARAMETER A parameter is invalid.
  @retval EFI_DEVICE_ERROR      The physical device reported an error.
  @retval EFI_NOT_READY         The physical device is busy or not ready to process
                                this request.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USBFN_IO_SET_ENDPOINT_STALL_STATE)(
  IN     EFI_USBFN_IO_PROTOCOL         *This,
  IN     UINT8                         EndpointIndex,
  IN     EFI_USBFN_ENDPOINT_DIRECTION  Direction,
  IN OUT BOOLEAN                       *State
  );

/**
  This function is called repeatedly to get information on USB bus states,
  receive-completion and transmit-completion events on the endpoints, and
  notification on setup packet on endpoint 0.

  A class driver must call EFI_USBFN_IO_PROTOCOL.EventHandler()repeatedly
  to receive updates on the transfer status and number of bytes transferred
  on various endpoints.

  @param[in]      This          A pointer to the EFI_USBFN_IO_PROTOCOL instance.
  @param[out]     Message       Indicates the event that initiated this notification.
  @param[in, out] PayloadSize   On input, the size of the memory pointed by
                                Payload. On output, the amount of data returned
                                in Payload.
  @param[out]     Payload       A pointer to EFI_USBFN_MESSAGE_PAYLOAD instance
                                to return additional payload for current message.

  @retval EFI_SUCCESS           The function returned successfully.
  @retval EFI_INVALID_PARAMETER A parameter is invalid.
  @retval EFI_DEVICE_ERROR      The physical device reported an error.
  @retval EFI_NOT_READY         The physical device is busy or not ready to process
                                this request.
  @retval EFI_BUFFER_TOO_SMALL  The Supplied buffer is not large enough to hold
                                the message payload.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USBFN_IO_EVENTHANDLER)(
  IN     EFI_USBFN_IO_PROTOCOL         *This,
  OUT EFI_USBFN_MESSAGE             *Message,
  IN OUT UINTN                         *PayloadSize,
  OUT EFI_USBFN_MESSAGE_PAYLOAD     *Payload
  );

/**
  This function handles transferring data to or from the host on the specified
  endpoint, depending on the direction specified.

  A class driver must call EFI_USBFN_IO_PROTOCOL.EventHandler() repeatedly to
  receive updates on the transfer status and the number of bytes transferred on
  various endpoints. Upon an update of the transfer status, the Buffer field of
  the EFI_USBFN_TRANSFER_RESULT structure (as described in the function description
  for EFI_USBFN_IO_PROTOCOL.EventHandler()) must be initialized with the Buffer
  pointer that was supplied to this method.

  The overview of the call sequence is illustrated in the Figure 54.

  This function should fail with EFI_INVALID_PARAMETER if the specified direction
  is incorrect for the endpoint.

  @param[in]      This          A pointer to the EFI_USBFN_IO_PROTOCOL instance.
  @param[in]      EndpointIndex Indicates the endpoint on which TX or RX transfer
                                needs to take place.
  @param[in]      Direction     Direction of the endpoint.
  @param[in, out] BufferSize    If Direction is EfiUsbEndpointDirectionDeviceRx:
                                  On input, the size of the Bufferin bytes.
                                  On output, the amount of data returned in Buffer
                                  in bytes.
                                If Direction is EfiUsbEndpointDirectionDeviceTx:
                                  On input, the size of the Bufferin bytes.
                                  On output, the amount of data transmitted in bytes.
  @param[in, out] Buffer        If Direction is EfiUsbEndpointDirectionDeviceRx:
                                  The Buffer to return the received data.
                                If Direction is EfiUsbEndpointDirectionDeviceTx:
                                  The Buffer that contains the data to be transmitted.

  @retval EFI_SUCCESS           The function returned successfully.
  @retval EFI_INVALID_PARAMETER A parameter is invalid.
  @retval EFI_DEVICE_ERROR      The physical device reported an error.
  @retval EFI_NOT_READY         The physical device is busy or not ready to process
                                this request.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USBFN_IO_TRANSFER)(
  IN     EFI_USBFN_IO_PROTOCOL         *This,
  IN     UINT8                         EndpointIndex,
  IN     EFI_USBFN_ENDPOINT_DIRECTION  Direction,
  IN OUT UINTN                         *BufferSize,
  IN OUT VOID                          *Buffer
  );

/**
  Returns the maximum supported transfer size.

  Returns the maximum number of bytes that the underlying controller can accommodate
  in a single transfer.

  @param[in]  This              A pointer to the EFI_USBFN_IO_PROTOCOL instance.
  @param[out] MaxTransferSize   The maximum supported transfer size, in bytes.

  @retval EFI_SUCCESS           The function returned successfully.
  @retval EFI_INVALID_PARAMETER A parameter is invalid.
  @retval EFI_DEVICE_ERROR      The physical device reported an error.
  @retval EFI_NOT_READY         The physical device is busy or not ready to process
                                this request.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USBFN_IO_GET_MAXTRANSFER_SIZE)(
  IN     EFI_USBFN_IO_PROTOCOL         *This,
  OUT UINTN                         *MaxTransferSize
  );

/**
  Allocates a transfer buffer of the specified sizethat satisfies the controller
  requirements.

  The AllocateTransferBuffer() function allocates a memory region of Size bytes and
  returns the address of the allocated memory that satisfies the underlying controller
  requirements in the location referenced by Buffer.

  The allocated transfer buffer must be freed using a matching call to
  EFI_USBFN_IO_PROTOCOL.FreeTransferBuffer()function.

  @param[in]  This              A pointer to the EFI_USBFN_IO_PROTOCOL instance.
  @param[in]  Size              The number of bytes to allocate for the transfer buffer.
  @param[out] Buffer            A pointer to a pointer to the allocated buffer if the
                                call succeeds; undefined otherwise.

  @retval EFI_SUCCESS           The function returned successfully.
  @retval EFI_INVALID_PARAMETER A parameter is invalid.
  @retval EFI_OUT_OF_RESOURCES  The requested transfer buffer could not be allocated.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USBFN_IO_ALLOCATE_TRANSFER_BUFFER)(
  IN     EFI_USBFN_IO_PROTOCOL         *This,
  IN     UINTN                         Size,
  OUT VOID                          **Buffer
  );

/**
  Deallocates the memory allocated for the transfer buffer by the
  EFI_USBFN_IO_PROTOCOL.AllocateTransferBuffer() function.

  The EFI_USBFN_IO_PROTOCOL.FreeTransferBuffer() function deallocates the
  memory specified by Buffer. The Buffer that is freed must have been allocated
  by EFI_USBFN_IO_PROTOCOL.AllocateTransferBuffer().

  @param[in]  This              A pointer to the EFI_USBFN_IO_PROTOCOL instance.
  @param[in]  Buffer            A pointer to the transfer buffer to deallocate.

  @retval EFI_SUCCESS           The function returned successfully.
  @retval EFI_INVALID_PARAMETER A parameter is invalid.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USBFN_IO_FREE_TRANSFER_BUFFER)(
  IN  EFI_USBFN_IO_PROTOCOL         *This,
  IN  VOID                          *Buffer
  );

/**
  This function supplies power to the USB controller if needed and initializes
  the hardware and the internal data structures. The port must not be activated
  by this function.

  @param[in]  This              A pointer to the EFI_USBFN_IO_PROTOCOL instance.

  @retval EFI_SUCCESS           The function returned successfully.
  @retval EFI_INVALID_PARAMETER A parameter is invalid.
  @retval EFI_DEVICE_ERROR      The physical device reported an error.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USBFN_IO_START_CONTROLLER)(
  IN  EFI_USBFN_IO_PROTOCOL         *This
  );

/**
  This function stops the USB hardware device.

  @param[in]  This              A pointer to the EFI_USBFN_IO_PROTOCOL instance.

  @retval EFI_SUCCESS           The function returned successfully.
  @retval EFI_INVALID_PARAMETER A parameter is invalid.
  @retval EFI_DEVICE_ERROR      The physical device reported an error.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USBFN_IO_STOP_CONTROLLER)(
  IN  EFI_USBFN_IO_PROTOCOL         *This
  );

/**
  This function sets the configuration policy for the specified non-control
  endpoint.

  This function can only be called before EFI_USBFN_IO_PROTOCOL.StartController()
  or after EFI_USBFN_IO_PROTOCOL.StopController() has been called.

  @param[in]  This              A pointer to the EFI_USBFN_IO_PROTOCOL instance.
  @param[in]  EndpointIndex     Indicates the non-control endpoint for which the
                                policy needs to be set.
  @param[in]  Direction         Direction of the endpoint.
  @param[in]  PolicyType        Policy type the user is trying to set for the
                                specified non-control endpoint.
  @param[in]  BufferSize        The size of the Bufferin bytes.
  @param[in]  Buffer            The new value for the policy parameter that
                                PolicyType specifies.

  @retval EFI_SUCCESS           The function returned successfully.
  @retval EFI_INVALID_PARAMETER A parameter is invalid.
  @retval EFI_DEVICE_ERROR      The physical device reported an error.
  @retval EFI_UNSUPPORTED       Changing this policy value is not supported.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USBFN_IO_SET_ENDPOINT_POLICY)(
  IN  EFI_USBFN_IO_PROTOCOL         *This,
  IN  UINT8                         EndpointIndex,
  IN  EFI_USBFN_ENDPOINT_DIRECTION  Direction,
  IN  EFI_USBFN_POLICY_TYPE         PolicyType,
  IN  UINTN                         BufferSize,
  IN  VOID                          *Buffer
  );

/**
  This function sets the configuration policy for the specified non-control
  endpoint.

  This function can only be called before EFI_USBFN_IO_PROTOCOL.StartController()
  or after EFI_USBFN_IO_PROTOCOL.StopController() has been called.

  @param[in]      This          A pointer to the EFI_USBFN_IO_PROTOCOL instance.
  @param[in]      EndpointIndex Indicates the non-control endpoint for which the
                                policy needs to be set.
  @param[in]      Direction     Direction of the endpoint.
  @param[in]      PolicyType    Policy type the user is trying to retrieve for
                                the specified non-control endpoint.
  @param[in, out] BufferSize    On input, the size of Bufferin bytes. On output,
                                the amount of data returned in Bufferin bytes.
  @param[in, out] Buffer        A pointer to a buffer to return requested endpoint
                                policy value.

  @retval EFI_SUCCESS           The function returned successfully.
  @retval EFI_INVALID_PARAMETER A parameter is invalid.
  @retval EFI_DEVICE_ERROR      The specified policy value is not supported.
  @retval EFI_BUFFER_TOO_SMALL  Supplied buffer is not large enough to hold requested
                                policy value.

**/
typedef
EFI_STATUS
(EFIAPI *EFI_USBFN_IO_GET_ENDPOINT_POLICY)(
  IN     EFI_USBFN_IO_PROTOCOL         *This,
  IN     UINT8                         EndpointIndex,
  IN     EFI_USBFN_ENDPOINT_DIRECTION  Direction,
  IN     EFI_USBFN_POLICY_TYPE         PolicyType,
  IN OUT UINTN                         *BufferSize,
  IN OUT VOID                          *Buffer
  );

///
/// The EFI_USBFN_IO_PROTOCOL provides basic data transactions and basic USB
/// controller management for a USB Function port.
///
struct _EFI_USBFN_IO_PROTOCOL {
  UINT32                                      Revision;
  EFI_USBFN_IO_DETECT_PORT                    DetectPort;
  EFI_USBFN_IO_CONFIGURE_ENABLE_ENDPOINTS     ConfigureEnableEndpoints;
  EFI_USBFN_IO_GET_ENDPOINT_MAXPACKET_SIZE    GetEndpointMaxPacketSize;
  EFI_USBFN_IO_GET_DEVICE_INFO                GetDeviceInfo;
  EFI_USBFN_IO_GET_VENDOR_ID_PRODUCT_ID       GetVendorIdProductId;
  EFI_USBFN_IO_ABORT_TRANSFER                 AbortTransfer;
  EFI_USBFN_IO_GET_ENDPOINT_STALL_STATE       GetEndpointStallState;
  EFI_USBFN_IO_SET_ENDPOINT_STALL_STATE       SetEndpointStallState;
  EFI_USBFN_IO_EVENTHANDLER                   EventHandler;
  EFI_USBFN_IO_TRANSFER                       Transfer;
  EFI_USBFN_IO_GET_MAXTRANSFER_SIZE           GetMaxTransferSize;
  EFI_USBFN_IO_ALLOCATE_TRANSFER_BUFFER       AllocateTransferBuffer;
  EFI_USBFN_IO_FREE_TRANSFER_BUFFER           FreeTransferBuffer;
  EFI_USBFN_IO_START_CONTROLLER               StartController;
  EFI_USBFN_IO_STOP_CONTROLLER                StopController;
  EFI_USBFN_IO_SET_ENDPOINT_POLICY            SetEndpointPolicy;
  EFI_USBFN_IO_GET_ENDPOINT_POLICY            GetEndpointPolicy;
};

extern EFI_GUID  gEfiUsbFunctionIoProtocolGuid;

// ---- PlatformUsbfnLib.h ----
#ifndef _PLATFORM_USBFN_LIB_H_
#define _PLATFORM_USBFN_LIB_H_

//
// UTMI+ Data Bus Width of the attached USB 2.0 PHY.
//
typedef enum {
  UsbfnUtmiWidth8Bit = 0,
  UsbfnUtmiWidth16Bit
} USBFN_UTMI_WIDTH;

//
// Everything the generic DWC3 Driver needs to know about the SoC it runs on.
//
// Each S5EXXXXPkg fills this in from its own PlatformUsbfnLib instance, which
// keeps every Address, Clock and PHY Quirk out of the Controller Driver.
//
typedef struct {
  //
  // MMIO Base of the DWC3 Controller. The Global Register Block lives at
  // Offset 0xC100 of this Address.
  //
  EFI_PHYSICAL_ADDRESS ControllerBase;

  //
  // Highest Bus Speed the SoC Integration is able to run at. The Driver
  // never negotiates above this. USB 3.x requires the Combo PHY to be
  // brought up, so most Platforms report UsbBusSpeedHigh here.
  //
  EFI_USB_BUS_SPEED    MaximumSpeed;

  //
  // UTMI+ Interface Width. Selects GUSB2PHYCFG.PHYIF and the matching
  // USBTRDTIM Turnaround Time.
  //
  USBFN_UTMI_WIDTH     UtmiWidth;

  //
  // Clear when the UTMI+ PHY has no free running Clock, which makes the
  // Driver clear GUSB2PHYCFG.U2_FREECLK_EXISTS. Getting this wrong upsets
  // Frame Timing and Suspend Handling.
  //
  BOOLEAN              Usb2FreeClockExists;

  //
  // GFLADJ. The Reference Clock feeding the Controller is rarely the 30 MHz
  // the Reset Value assumes, and High Speed Frame Timing drifts if it is
  // left alone. The Driver applies Value over Mask when Mask is non zero.
  //
  UINT32               FrameLengthAdjustMask;
  UINT32               FrameLengthAdjustValue;

  //
  // Set when the SuperSpeed PHY is not brought up. The Driver then leaves
  // GUSB3PIPECTL.SUSPHY set and skips the PIPE3 PHY Soft Reset.
  //
  BOOLEAN              SuperSpeedPhyDisabled;

  //
  // Number of Physical Endpoints (2 * Logical Endpoints) the Controller
  // implements. Read from GHWPARAMS3 when left at 0.
  //
  UINT8                NumEndpoints;

  //
  // USB Device Descriptor Identity reported through GetVendorIdProductId().
  //
  UINT16               VendorId;
  UINT16               ProductId;
} USBFN_PLATFORM_DATA;

/**
  Returns the SoC Specific Configuration of the DWC3 Controller.

  @param[out] PlatformData                 - The SoC Specific Configuration.

  @return EFI_SUCCESS                      - Successfully returned the Configuration.
  @return EFI_INVALID_PARAMETER            - The "PlatformData" Parameter is NULL.
  @return EFI_UNSUPPORTED                  - The SoC has no USB Function Controller.
**/
EFI_STATUS
UsbfnPlatformGetData (OUT USBFN_PLATFORM_DATA *PlatformData);

/**
  Powers up the USB Block and brings the PHY out of Reset.

  This is called before the Controller is touched, so it has to take care of
  Power Domains, Clocks, PHY Isolation and the PHY Bring-up Sequence itself.

  @return EFI_SUCCESS                      - The PHY is ready.
  @return EFI_DEVICE_ERROR                 - The PHY failed to come up.
**/
EFI_STATUS
UsbfnPlatformPhyInit (VOID);

/**
  Puts the PHY back into Reset and re-isolates the USB Block.

  @return EFI_SUCCESS                      - The PHY was shut down.
**/
EFI_STATUS
UsbfnPlatformPhyExit (VOID);

/**
  Tells whether a USB Host is currently attached.

  Platforms without a way to sample VBUS should return TRUE, in which case
  the Driver falls back to the Link State reported by the Controller.

  @return TRUE                             - VBUS is present.
  @return FALSE                            - VBUS is absent.
**/
BOOLEAN
UsbfnPlatformIsVbusPresent (VOID);

VOID UsbfnPlatformDriverStatus (EFI_STATUS Status);
VOID UsbfnPlatformEvent (UINT32 Event);
#endif /* _PLATFORM_USBFN_LIB_H_ */

// ---- Ace6XnuDwc3.h ----
#ifndef _DWC3_H_
#define _DWC3_H_

//
// Global Registers
//
#define DWC3_GSBUSCFG0              0xC100
#define DWC3_GSBUSCFG1              0xC104
#define DWC3_GCTL                   0xC110
#define DWC3_GSTS                   0xC118
#define DWC3_GUCTL1                 0xC11C
#define DWC3_GSNPSID                0xC120
#define DWC3_GUCTL                  0xC12C
#define DWC3_GHWPARAMS0             0xC140
#define DWC3_GHWPARAMS1             0xC144
#define DWC3_GHWPARAMS2             0xC148
#define DWC3_GHWPARAMS3             0xC14C
#define DWC3_GHWPARAMS4             0xC150
#define DWC3_GHWPARAMS5             0xC154
#define DWC3_GHWPARAMS6             0xC158
#define DWC3_GHWPARAMS7             0xC15C
#define DWC3_GUCTL2                 0xC19C
#define DWC3_GUSB2PHYCFG(n)         (0xC200 + ((n) * 0x04))
#define DWC3_GUSB3PIPECTL(n)        (0xC2C0 + ((n) * 0x04))
#define DWC3_GTXFIFOSIZ(n)          (0xC300 + ((n) * 0x04))
#define DWC3_GRXFIFOSIZ(n)          (0xC380 + ((n) * 0x04))
#define DWC3_GEVNTADRLO(n)          (0xC400 + ((n) * 0x10))
#define DWC3_GEVNTADRHI(n)          (0xC404 + ((n) * 0x10))
#define DWC3_GEVNTSIZ(n)            (0xC408 + ((n) * 0x10))
#define DWC3_GEVNTCOUNT(n)          (0xC40C + ((n) * 0x10))
#define DWC3_GHWPARAMS8             0xC600
#define DWC3_GFLADJ                 0xC630

//
// GFLADJ
//
#define DWC3_GFLADJ_REFCLK_240MHZDECR_PLS1  BIT31
#define DWC3_GFLADJ_REFCLK_240MHZ_DECR(n)   ((n) << 24)
#define DWC3_GFLADJ_REFCLK_240MHZ_DECR_MASK DWC3_GFLADJ_REFCLK_240MHZ_DECR (0x7F)
#define DWC3_GFLADJ_REFCLK_LPM_SEL          BIT23
#define DWC3_GFLADJ_REFCLK_FLADJ(n)         ((n) << 8)
#define DWC3_GFLADJ_REFCLK_FLADJ_MASK       DWC3_GFLADJ_REFCLK_FLADJ (0x3FFF)
#define DWC3_GFLADJ_30MHZ_SDBND_SEL         BIT7
#define DWC3_GFLADJ_30MHZ_MASK              0x3F

//
// Device Registers
//
#define DWC3_DCFG                   0xC700
#define DWC3_DCTL                   0xC704
#define DWC3_DEVTEN                 0xC708
#define DWC3_DSTS                   0xC70C
#define DWC3_DGCMDPAR               0xC710
#define DWC3_DGCMD                  0xC714
#define DWC3_DALEPENA               0xC720

//
// Device Endpoint Command Registers. "n" is the Physical Endpoint Number.
//
#define DWC3_DEP_BASE(n)            (0xC800 + ((n) * 0x10))
#define DWC3_DEPCMDPAR2             0x00
#define DWC3_DEPCMDPAR1             0x04
#define DWC3_DEPCMDPAR0             0x08
#define DWC3_DEPCMD                 0x0C

//
// GSNPSID
//
#define DWC3_GSNPSID_MASK           0xFFFF0000
#define DWC3_GSNPSID_USB3           0x55330000
#define DWC3_GSNPSID_USB31          0x33310000
#define DWC3_REVISION_MASK          0x0000FFFF

//
// GCTL
//
#define DWC3_GCTL_PWRDNSCALE(n)     ((n) << 19)
#define DWC3_GCTL_PWRDNSCALE_MASK   DWC3_GCTL_PWRDNSCALE (0x1FFF)
#define DWC3_GCTL_U2RSTECN          BIT16
#define DWC3_GCTL_RAMCLKSEL(x)      (((x) & 0x3) << 6)
#define DWC3_GCTL_PRTCAP(n)         (((n) & (3 << 12)) >> 12)
#define DWC3_GCTL_PRTCAPDIR(n)      ((n) << 12)
#define DWC3_GCTL_PRTCAP_HOST       1
#define DWC3_GCTL_PRTCAP_DEVICE     2
#define DWC3_GCTL_PRTCAP_OTG        3
#define DWC3_GCTL_CORESOFTRESET     BIT11
#define DWC3_GCTL_SOFITPSYNC        BIT10
#define DWC3_GCTL_SCALEDOWN(n)      ((n) << 4)
#define DWC3_GCTL_SCALEDOWN_MASK    DWC3_GCTL_SCALEDOWN (3)
#define DWC3_GCTL_DISSCRAMBLE       BIT3
#define DWC3_GCTL_U2EXIT_LFPS       BIT2
#define DWC3_GCTL_GBLHIBERNATIONEN  BIT1
#define DWC3_GCTL_DSBLCLKGTNG       BIT0

//
// GUSB2PHYCFG
//
#define DWC3_GUSB2PHYCFG_PHYSOFTRST         BIT31
#define DWC3_GUSB2PHYCFG_U2_FREECLK_EXISTS  BIT30
#define DWC3_GUSB2PHYCFG_ENBLSLPM           BIT8
#define DWC3_GUSB2PHYCFG_SUSPHY             BIT6
#define DWC3_GUSB2PHYCFG_ULPI_UTMI          BIT4
#define DWC3_GUSB2PHYCFG_PHYIF(n)           ((n) << 3)
#define DWC3_GUSB2PHYCFG_PHYIF_MASK         DWC3_GUSB2PHYCFG_PHYIF (1)
#define DWC3_GUSB2PHYCFG_USBTRDTIM(n)       ((n) << 10)
#define DWC3_GUSB2PHYCFG_USBTRDTIM_MASK     DWC3_GUSB2PHYCFG_USBTRDTIM (0xF)

#define UTMI_PHYIF_8_BIT                    0
#define UTMI_PHYIF_16_BIT                   1
#define USBTRDTIM_UTMI_8_BIT                9
#define USBTRDTIM_UTMI_16_BIT               5

//
// GUSB3PIPECTL
//
#define DWC3_GUSB3PIPECTL_PHYSOFTRST    BIT31
#define DWC3_GUSB3PIPECTL_UX_EXIT_PX    BIT27
#define DWC3_GUSB3PIPECTL_REQP1P2P3     BIT24
#define DWC3_GUSB3PIPECTL_DEP1P2P3(n)   ((n) << 19)
#define DWC3_GUSB3PIPECTL_DEP1P2P3_EN   DWC3_GUSB3PIPECTL_DEP1P2P3 (1)
#define DWC3_GUSB3PIPECTL_SUSPHY        BIT17

//
// GEVNTSIZ / GEVNTCOUNT
//
#define DWC3_GEVNTSIZ_INTMASK       BIT31
#define DWC3_GEVNTSIZ_SIZE(n)       ((n) & 0xFFFF)
#define DWC3_GEVNTCOUNT_MASK        0xFFFC
#define DWC3_GEVNTCOUNT_EHB         BIT31

//
// GHWPARAMS
//
#define DWC3_GHWPARAMS0_MODE(n)     ((n) & 0x3)
#define DWC3_GHWPARAMS0_MODE_GADGET 0
#define DWC3_GHWPARAMS0_MODE_HOST   1
#define DWC3_GHWPARAMS0_MODE_DRD    2
#define DWC3_GHWPARAMS0_MDWIDTH(n)  (((n) >> 8) & 0xFF)
#define DWC3_GHWPARAMS1_EN_PWROPT(n)   (((n) & (3 << 24)) >> 24)
#define DWC3_GHWPARAMS1_EN_PWROPT_HIB  2
#define DWC3_GHWPARAMS3_HSPHY_IFC(n)   (((n) & (3 << 2)) >> 2)
#define DWC3_GHWPARAMS3_HSPHY_IFC_UTMI 1
#define DWC3_GHWPARAMS3_NUM_EPS(n)     (((n) & (0x3F << 12)) >> 12)
#define DWC3_GHWPARAMS3_NUM_IN_EPS(n)  (((n) & (0x1F << 18)) >> 18)

//
// DCFG
//
#define DWC3_DCFG_DEVADDR(a)        ((a) << 3)
#define DWC3_DCFG_DEVADDR_MASK      DWC3_DCFG_DEVADDR (0x7F)
#define DWC3_DCFG_SPEED_MASK        (7 << 0)
#define DWC3_DCFG_SUPERSPEED_PLUS   (5 << 0)
#define DWC3_DCFG_SUPERSPEED        (4 << 0)
#define DWC3_DCFG_HIGHSPEED         (0 << 0)
#define DWC3_DCFG_FULLSPEED         BIT0
#define DWC3_DCFG_LOWSPEED          (2 << 0)
#define DWC3_DCFG_NUMP_SHIFT        17
#define DWC3_DCFG_NUMP(n)           (((n) >> DWC3_DCFG_NUMP_SHIFT) & 0x1F)
#define DWC3_DCFG_NUMP_MASK         (0x1F << DWC3_DCFG_NUMP_SHIFT)
#define DWC3_DCFG_LPM_CAP           BIT22

//
// DCTL
//
#define DWC3_DCTL_RUN_STOP          BIT31
#define DWC3_DCTL_CSFTRST           BIT30
#define DWC3_DCTL_LSFTRST           BIT29
#define DWC3_DCTL_HIRD_THRES(n)     ((n) << 24)
#define DWC3_DCTL_HIRD_THRES_MASK   (0x1F << 24)
#define DWC3_DCTL_KEEP_CONNECT      BIT19
#define DWC3_DCTL_L1_HIBER_EN       BIT18
#define DWC3_DCTL_CRS               BIT17
#define DWC3_DCTL_CSS               BIT16
#define DWC3_DCTL_INITU2ENA         BIT12
#define DWC3_DCTL_ACCEPTU2ENA       BIT11
#define DWC3_DCTL_INITU1ENA         BIT10
#define DWC3_DCTL_ACCEPTU1ENA       BIT9
#define DWC3_DCTL_ULSTCHNGREQ_MASK  (0x0F << 5)
#define DWC3_DCTL_ULSTCHNGREQ(n)    (((n) << 5) & DWC3_DCTL_ULSTCHNGREQ_MASK)
#define DWC3_DCTL_TSTCTRL_MASK      (0x0F << 1)

//
// DEVTEN
//
#define DWC3_DEVTEN_EVNTOVERFLOWEN  BIT11
#define DWC3_DEVTEN_CMDCMPLTEN      BIT10
#define DWC3_DEVTEN_ERRTICERREN     BIT9
#define DWC3_DEVTEN_SOFEN           BIT7
#define DWC3_DEVTEN_EOPFEN          BIT6
#define DWC3_DEVTEN_WKUPEVTEN       BIT4
#define DWC3_DEVTEN_ULSTCNGEN       BIT3
#define DWC3_DEVTEN_CONNECTDONEEN   BIT2
#define DWC3_DEVTEN_USBRSTEN        BIT1
#define DWC3_DEVTEN_DISCONNEVTEN    BIT0

//
// DSTS
//
#define DWC3_DSTS_COREIDLE          BIT23
#define DWC3_DSTS_DEVCTRLHLT        BIT22
#define DWC3_DSTS_USBLNKST_MASK     (0x0F << 18)
#define DWC3_DSTS_USBLNKST(n)       (((n) & DWC3_DSTS_USBLNKST_MASK) >> 18)
#define DWC3_DSTS_RXFIFOEMPTY       BIT17
#define DWC3_DSTS_SOFFN_MASK        (0x3FFF << 3)
#define DWC3_DSTS_CONNECTSPD        (7 << 0)
#define DWC3_DSTS_SUPERSPEED_PLUS   (5 << 0)
#define DWC3_DSTS_SUPERSPEED        (4 << 0)
#define DWC3_DSTS_HIGHSPEED         (0 << 0)
#define DWC3_DSTS_FULLSPEED         BIT0
#define DWC3_DSTS_LOWSPEED          (2 << 0)

//
// SuperSpeed Link States
//
#define DWC3_LINK_STATE_MASK        0x0F
#define DWC3_LINK_STATE_U0          0x00
#define DWC3_LINK_STATE_U1          0x01
#define DWC3_LINK_STATE_U2          0x02
#define DWC3_LINK_STATE_U3          0x03
#define DWC3_LINK_STATE_SS_DIS      0x04
#define DWC3_LINK_STATE_RESET       0x0E
#define DWC3_LINK_STATE_RESUME      0x0F

//
// USB 2.0 Link States. The Field is the same, the Encoding is not.
//
#define DWC3_LINK_STATE_HS_ON            0x00
#define DWC3_LINK_STATE_HS_SLEEP         0x02
#define DWC3_LINK_STATE_HS_SUSPEND       0x03
#define DWC3_LINK_STATE_HS_DISCONNECTED  0x04
#define DWC3_LINK_STATE_HS_EARLY_SUSPEND 0x05
#define DWC3_LINK_STATE_HS_RESET         0x06
#define DWC3_LINK_STATE_HS_RESUME        0x07

//
// Device Endpoint Command Register
//
#define DWC3_DEPCMD_PARAM_SHIFT     16
#define DWC3_DEPCMD_PARAM(x)        ((x) << DWC3_DEPCMD_PARAM_SHIFT)
#define DWC3_DEPCMD_GET_RSC_IDX(x)  (((x) >> DWC3_DEPCMD_PARAM_SHIFT) & 0x7F)
#define DWC3_DEPCMD_STATUS(x)       (((x) >> 12) & 0x0F)
#define DWC3_DEPCMD_HIPRI_FORCERM   BIT11
#define DWC3_DEPCMD_CLEARPENDIN     BIT11
#define DWC3_DEPCMD_CMDACT          BIT10
#define DWC3_DEPCMD_CMDIOC          BIT8

#define DWC3_DEPCMD_DEPSTARTCFG       0x09
#define DWC3_DEPCMD_ENDTRANSFER       0x08
#define DWC3_DEPCMD_UPDATETRANSFER    0x07
#define DWC3_DEPCMD_STARTTRANSFER     0x06
#define DWC3_DEPCMD_CLEARSTALL        0x05
#define DWC3_DEPCMD_SETSTALL          0x04
#define DWC3_DEPCMD_GETEPSTATE        0x03
#define DWC3_DEPCMD_SETTRANSFRESOURCE 0x02
#define DWC3_DEPCMD_SETEPCONFIG       0x01
#define DWC3_DEPCMD_CMD(x)            ((x) & 0xF)

#define DWC3_DEPCMD_TYPE_CONTROL    0
#define DWC3_DEPCMD_TYPE_ISOC       1
#define DWC3_DEPCMD_TYPE_BULK       2
#define DWC3_DEPCMD_TYPE_INTR       3

#define DWC3_DALEPENA_EP(n)         (1U << (n))

//
// DEPCFG Command Parameter 0
//
#define DWC3_DEPCFG_EP_TYPE(n)          (((n) & 0x3) << 1)
#define DWC3_DEPCFG_MAX_PACKET_SIZE(n)  (((n) & 0x7FF) << 3)
#define DWC3_DEPCFG_FIFO_NUMBER(n)      (((n) & 0x1F) << 17)
#define DWC3_DEPCFG_BURST_SIZE(n)       (((n) & 0xF) << 22)
#define DWC3_DEPCFG_DATA_SEQ_NUM(n)     ((n) << 26)
#define DWC3_DEPCFG_ACTION_INIT         (0U << 30)
#define DWC3_DEPCFG_ACTION_RESTORE      BIT30
#define DWC3_DEPCFG_ACTION_MODIFY       (2U << 30)

//
// DEPCFG Command Parameter 1
//
#define DWC3_DEPCFG_INT_NUM(n)          (((n) & 0x1F) << 0)
#define DWC3_DEPCFG_XFER_COMPLETE_EN    BIT8
#define DWC3_DEPCFG_XFER_IN_PROGRESS_EN BIT9
#define DWC3_DEPCFG_XFER_NOT_READY_EN   BIT10
#define DWC3_DEPCFG_FIFO_ERROR_EN       BIT11
#define DWC3_DEPCFG_STREAM_EVENT_EN     BIT13
#define DWC3_DEPCFG_BINTERVAL_M1(n)     (((n) & 0xFF) << 16)
#define DWC3_DEPCFG_STREAM_CAPABLE      BIT24
#define DWC3_DEPCFG_EP_NUMBER(n)        (((n) & 0x1F) << 25)
#define DWC3_DEPCFG_BULK_BASED          BIT30
#define DWC3_DEPCFG_FIFO_BASED          BIT31

//
// DEPXFERCFG Command Parameter 0
//
#define DWC3_DEPXFERCFG_NUM_XFER_RES(n) ((n) & 0xFFFF)

#define DWC3_TRB_SIZE_MASK          0x00FFFFFF
#define DWC3_TRB_SIZE_LENGTH(n)     ((n) & DWC3_TRB_SIZE_MASK)
#define DWC3_TRB_SIZE_TRBSTS(n)     (((n) & (0x0FU << 28)) >> 28)

#define DWC3_TRBSTS_OK              0
#define DWC3_TRBSTS_MISSED_ISOC     1
#define DWC3_TRBSTS_SETUP_PENDING   2
#define DWC3_TRB_STS_XFER_IN_PROG   4

#define DWC3_TRB_CTRL_HWO           BIT0
#define DWC3_TRB_CTRL_LST           BIT1
#define DWC3_TRB_CTRL_CHN           BIT2
#define DWC3_TRB_CTRL_CSP           BIT3
#define DWC3_TRB_CTRL_TRBCTL(n)     (((n) & 0x3F) << 4)
#define DWC3_TRB_CTRL_ISP_IMI       BIT10
#define DWC3_TRB_CTRL_IOC           BIT11
#define DWC3_TRB_CTRL_SID_SOFN(n)   (((n) & 0xFFFF) << 14)

#define DWC3_TRBCTL_NORMAL            DWC3_TRB_CTRL_TRBCTL (1)
#define DWC3_TRBCTL_CONTROL_SETUP     DWC3_TRB_CTRL_TRBCTL (2)
#define DWC3_TRBCTL_CONTROL_STATUS2   DWC3_TRB_CTRL_TRBCTL (3)
#define DWC3_TRBCTL_CONTROL_STATUS3   DWC3_TRB_CTRL_TRBCTL (4)
#define DWC3_TRBCTL_CONTROL_DATA      DWC3_TRB_CTRL_TRBCTL (5)
#define DWC3_TRBCTL_ISOCHRONOUS_FIRST DWC3_TRB_CTRL_TRBCTL (6)
#define DWC3_TRBCTL_ISOCHRONOUS       DWC3_TRB_CTRL_TRBCTL (7)
#define DWC3_TRBCTL_LINK_TRB          DWC3_TRB_CTRL_TRBCTL (8)

//
// Event Buffer Entries
//
#define DWC3_EVENT_IS_ENDPOINT(e)       (((e) & BIT0) == 0)

//
// Endpoint Specific Event Layout
//
#define DWC3_DEPEVT_EPNUMBER(e)         (((e) >> 1) & 0x1F)
#define DWC3_DEPEVT_TYPE(e)             (((e) >> 6) & 0x0F)
#define DWC3_DEPEVT_STATUS(e)           (((e) >> 12) & 0x0F)
#define DWC3_DEPEVT_PARAMETERS(e)       (((e) >> 16) & 0xFFFF)

#define DWC3_DEPEVT_XFERCOMPLETE        0x01
#define DWC3_DEPEVT_XFERINPROGRESS      0x02
#define DWC3_DEPEVT_XFERNOTREADY        0x03
#define DWC3_DEPEVT_RXTXFIFOEVT         0x04
#define DWC3_DEPEVT_STREAMEVT           0x06
#define DWC3_DEPEVT_EPCMDCMPLT          0x07

#define DEPEVT_STATUS_BUSERR            BIT0
#define DEPEVT_STATUS_SHORT             BIT1
#define DEPEVT_STATUS_IOC               BIT2
#define DEPEVT_STATUS_LST               BIT3

#define DEPEVT_STATUS_TRANSFER_ACTIVE   BIT3
#define DEPEVT_STATUS_CONTROL_DATA      1
#define DEPEVT_STATUS_CONTROL_STATUS    2
#define DEPEVT_STATUS_CONTROL_PHASE(n)  ((n) & 3)

#define DEPEVT_TRANSFER_NO_RESOURCE     1
#define DEPEVT_TRANSFER_BUS_EXPIRY      2

#define DWC3_DEVT_CATEGORY(e)           (((e) >> 1) & 0x7F)
#define DWC3_DEVT_TYPE(e)               (((e) >> 8) & 0x0F)
#define DWC3_DEVT_INFO(e)               (((e) >> 16) & 0x1FF)

#define DWC3_EVENT_TYPE_DEV             0

#define DWC3_DEVICE_EVENT_DISCONNECT          0
#define DWC3_DEVICE_EVENT_RESET               1
#define DWC3_DEVICE_EVENT_CONNECT_DONE        2
#define DWC3_DEVICE_EVENT_LINK_STATUS_CHANGE  3
#define DWC3_DEVICE_EVENT_WAKEUP              4
#define DWC3_DEVICE_EVENT_HIBER_REQ           5
#define DWC3_DEVICE_EVENT_EOPF                6
#define DWC3_DEVICE_EVENT_SOF                 7
#define DWC3_DEVICE_EVENT_ERRATIC_ERROR       9
#define DWC3_DEVICE_EVENT_CMD_CMPL            10
#define DWC3_DEVICE_EVENT_OVERFLOW            11

//
// Transfer Request Block
//
#pragma pack(1)
typedef struct {
  UINT32 BufferPtrLow;
  UINT32 BufferPtrHigh;
  UINT32 Size;
  UINT32 Control;
} DWC3_TRB;
#pragma pack()

#endif /* _DWC3_H_ */

// ---- UsbfnAce6XnuDwc3Dxe.h ----
#ifndef _USBFN_DWC3_DXE_H_
#define _USBFN_DWC3_DXE_H_

#define DWC3_MAX_PHYSICAL_EP      16
#define DWC3_MAX_LOGICAL_EP       (DWC3_MAX_PHYSICAL_EP / 2)

#define DWC3_PHYS_EP(EpIndex, Direction) \
  (((EpIndex) << 1) | (((Direction) == EfiUsbEndpointDirectionDeviceTx) ? 1 : 0))

#define DWC3_EP0_OUT              0
#define DWC3_EP0_IN               1

#define DWC3_EVENT_BUFFER_SIZE    SIZE_4KB

#define DWC3_TRB_PER_EP           4

#define DWC3_EP0_BOUNCE_SIZE      SIZE_1KB

#define DWC3_MAX_TRANSFER_SIZE    (DWC3_TRB_SIZE_MASK & ~(SIZE_4KB - 1))

#define DWC3_RESET_TIMEOUT_US     500000
#define DWC3_CMD_TIMEOUT_US       500000
#define DWC3_RUNSTOP_TIMEOUT_US   500000

#define DWC3_START_XFER_ATTEMPTS  3

#define DWC3_EP0_ARM_CONFIGURE    1
#define DWC3_EP0_ARM_BUS_RESET    2
#define DWC3_EP0_ARM_STATUS_DONE  3
#define DWC3_EP0_ARM_STALL        4
#define DWC3_EP0_ARM_CONNECT_DONE 5

#define DWC3_MESSAGE_QUEUE_DEPTH  32

#define DWC3_EVENT_TRACE_BUDGET   48

#define DWC3_MAX_TRANSFER_BUFFERS 16

#define DWC3_DEV_SIGNATURE  SIGNATURE_32 ('D', 'W', 'C', '3')
#define DWC3_DEV_FROM_PROTOCOL(a) \
  CR (a, DWC3_DEV, UsbfnIo, DWC3_DEV_SIGNATURE)

typedef struct {
  EFI_USBFN_MESSAGE         Message;
  EFI_USBFN_MESSAGE_PAYLOAD Payload;
} DWC3_MESSAGE;

typedef struct {
  VOID  *Buffer;
  UINTN  Pages;
} DWC3_TRANSFER_BUFFER;

typedef enum {
  Ace6XnuDwc3Ep0StateSetup = 0,
  Ace6XnuDwc3Ep0StateData,
  Ace6XnuDwc3Ep0StateStatus
} DWC3_EP0_STATE;

typedef struct {
  BOOLEAN                      Enabled;
  BOOLEAN                      Stalled;
  BOOLEAN                      TransferStarted;

  UINT8                        PhysEpNum;
  UINT8                        EpType;
  UINT16                       MaxPacketSize;
  UINT8                        ResourceIndex;

  DWC3_TRB                    *TrbPool;
  EFI_PHYSICAL_ADDRESS         TrbPoolPhys;

  VOID                        *TransferBuffer;
  UINTN                        TransferTrbLength;

  BOOLEAN                      ZeroLengthTermination;
} DWC3_ENDPOINT;

typedef struct {
  UINT32                       Signature;
  EFI_USBFN_IO_PROTOCOL        UsbfnIo;
  EFI_HANDLE                   Handle;

  USBFN_PLATFORM_DATA          Platform;
  UINTN                        Base;
  BOOLEAN                      IsUsb31;
  UINT8                        NumPhysicalEps;

  BOOLEAN                      Started;
  BOOLEAN                      Suspended;
  UINT8                        LinkState;
  EFI_USB_BUS_SPEED            Speed;

  UINT8                       *EventBuffer;
  EFI_PHYSICAL_ADDRESS         EventBufferPhys;
  UINT32                       EventPos;
  UINT32                       EventTraceBudget;

  UINT8                       *Ep0Buffer;
  EFI_PHYSICAL_ADDRESS         Ep0BufferPhys;
  DWC3_EP0_STATE               Ep0State;

  BOOLEAN                      ThreeStageSetup;

  BOOLEAN                      Ep0ExpectIn;
  BOOLEAN                      Ep0StatusStarted;
  EFI_USB_DEVICE_REQUEST       SetupPacket;
  BOOLEAN                      Ep0Bounced;
  VOID                        *Ep0BounceTarget;
  UINTN                        Ep0BounceLength;

  DWC3_ENDPOINT                Endpoints[DWC3_MAX_PHYSICAL_EP];
  DWC3_TRANSFER_BUFFER         TransferBuffers[DWC3_MAX_TRANSFER_BUFFERS];

  DWC3_MESSAGE                 Messages[DWC3_MESSAGE_QUEUE_DEPTH];
  UINT32                       MessageHead;
  UINT32                       MessageTail;
} DWC3_DEV;

EFI_STATUS
Ace6XnuDwc3CoreInit (IN DWC3_DEV *Dev);

VOID
Ace6XnuDwc3CoreExit (IN DWC3_DEV *Dev);

EFI_STATUS
Ace6XnuDwc3RunStop (
  IN DWC3_DEV *Dev,
  IN BOOLEAN   Run
  );

VOID
Ace6XnuDwc3EventBufferSetup (IN DWC3_DEV *Dev);

VOID
Ace6XnuDwc3EventBufferCleanup (IN DWC3_DEV *Dev);

VOID *
Ace6XnuDwc3AllocateDmaBuffer (
  IN  UINTN                 Size,
  OUT EFI_PHYSICAL_ADDRESS *PhysicalAddress
  );

VOID
Ace6XnuDwc3FreeDmaBuffer (
  IN VOID  *Buffer,
  IN UINTN  Size
  );

EFI_STATUS
Ace6XnuDwc3SendEpCommand (
  IN  DWC3_DEV *Dev,
  IN  UINT8     PhysEpNum,
  IN  UINT32    Command,
  IN  UINT32    Param0,
  IN  UINT32    Param1,
  IN  UINT32    Param2,
  OUT UINT32   *CommandRegister OPTIONAL
  );

EFI_STATUS
Ace6XnuDwc3EnableEndpoint (
  IN DWC3_DEV *Dev,
  IN UINT8     PhysEpNum,
  IN UINT8     EpType,
  IN UINT16    MaxPacketSize,
  IN BOOLEAN   Modify
  );

VOID
Ace6XnuDwc3DisableEndpoint (
  IN DWC3_DEV *Dev,
  IN UINT8     PhysEpNum
  );

EFI_STATUS
Ace6XnuDwc3StartTransfer (
  IN DWC3_DEV *Dev,
  IN UINT8     PhysEpNum,
  IN UINT64    BufferPhys,
  IN UINT32    Length,
  IN UINT32    TrbType
  );

VOID
Ace6XnuDwc3EndTransfer (
  IN DWC3_DEV *Dev,
  IN UINT8     PhysEpNum
  );

EFI_STATUS
Ace6XnuDwc3SetHalt (
  IN DWC3_DEV *Dev,
  IN UINT8     PhysEpNum,
  IN BOOLEAN   Stall
  );

VOID
Ace6XnuDwc3Ep0OutStart (IN DWC3_DEV *Dev);

VOID
Ace6XnuDwc3Ep0ResetState (IN DWC3_DEV *Dev);

VOID
Ace6XnuDwc3Ep0StallAndRestart (IN DWC3_DEV *Dev);

EFI_STATUS
Ace6XnuDwc3ProcessEvents (IN DWC3_DEV *Dev);

BOOLEAN
Ace6XnuDwc3PopMessage (
  IN  DWC3_DEV     *Dev,
  OUT DWC3_MESSAGE *Message
  );

#endif /* _USBFNDWC3DXE_H_ */

static DWC3_DEV xu_static_device;
static EFI_USBFN_IO_PROTOCOL *xu_protocol;
static EFI_STATUS xu_driver_status;
static struct ace6_usb_dma_pool xu_dma_pool;
static VOID *AllocateAlignedPages(UINTN pages,UINTN alignment){
 VOID *p=ace6_usb_dma_alloc(&xu_dma_pool,pages,alignment);if(p)ZeroMem(p,pages*4096);return p;
}
static VOID FreeAlignedPages(VOID *p,UINTN pages){(void)ace6_usb_dma_free(&xu_dma_pool,p,pages);}
#define FreePool(p) ((VOID)(p))

// ---- Ace6XnuDwc3Core.c (XNU host bindings) ----

VOID *Ace6XnuDwc3AllocateDmaBuffer(UINTN Size,EFI_PHYSICAL_ADDRESS *PhysicalAddress){
 if(!Size||Size>ACE6_XUSB_DMA_BYTES)return NULL;
 VOID *p=AllocateAlignedPages(EFI_SIZE_TO_PAGES(Size),SIZE_4KB);
 if(p&&PhysicalAddress)*PhysicalAddress=ace6_usb_dma_physical(&xu_dma_pool,p,Size);return p;
}
VOID Ace6XnuDwc3FreeDmaBuffer(VOID *p,UINTN Size){if(p&&Size)FreeAlignedPages(p,EFI_SIZE_TO_PAGES(Size));}

STATIC UINT32 Ace6ResetRead(UINT64 Address) { MemoryFence();UINT32 V=MmioRead32((UINTN)Address);MemoryFence();return V; }
STATIC VOID Ace6ResetWrite(UINT64 Address,UINT32 Value) { MmioWrite32((UINTN)Address,Value);MemoryFence(); }
STATIC VOID Ace6ResetDelay(UINT32 Us) { gBS->Stall(Us); }
STATIC
EFI_STATUS
Ace6XnuDwc3SoftReset (IN DWC3_DEV *Dev)
{
  struct ace6_usb_reset R;
  if(Dev->Base!=ACE6_USB_CORE)return EFI_UNSUPPORTED;
  UINT32 Code=ace6_usb_core_reset(Ace6ResetRead,Ace6ResetWrite,Ace6ResetDelay,DWC3_RUNSTOP_TIMEOUT_US,DWC3_RESET_TIMEOUT_US,&R);
  DEBUG((EFI_D_ERROR,"ACE6 USB RESET phase=%u code=%u cfg=%08x->%08x dctl=%08x dsts=%08x halt=%u reset=%u\n",R.phase,Code,R.before_cfg,R.after_cfg,R.dctl,R.dsts,R.halt_polls,R.reset_polls));
  if(Code==UsbResetHaltTimeout||Code==UsbResetSoftTimeout)return EFI_TIMEOUT;
  if(Code!=UsbResetReady)return EFI_DEVICE_ERROR;
  if(Dev->IsUsb31)gBS->Stall(50000);
  return EFI_SUCCESS;
}

STATIC
VOID
Ace6XnuDwc3PhyInterfaceSetup (IN DWC3_DEV *Dev)
{
  UINT32 Register;

  Register = MmioRead32 (Dev->Base + DWC3_GUSB3PIPECTL (0));

  if (Dev->Platform.SuperSpeedPhyDisabled) {
    Register |= DWC3_GUSB3PIPECTL_SUSPHY;
  } else {
    Register &= ~DWC3_GUSB3PIPECTL_SUSPHY;
    Register |= DWC3_GUSB3PIPECTL_DEP1P2P3_EN;
  }

  MmioWrite32 (Dev->Base + DWC3_GUSB3PIPECTL (0), Register);

  Register  = MmioRead32 (Dev->Base + DWC3_GUSB2PHYCFG (0));
  Register &= ~(DWC3_GUSB2PHYCFG_PHYIF_MASK | DWC3_GUSB2PHYCFG_USBTRDTIM_MASK);
  Register &= ~DWC3_GUSB2PHYCFG_ULPI_UTMI;

  if (Dev->Platform.UtmiWidth == UsbfnUtmiWidth16Bit) {
    Register |= DWC3_GUSB2PHYCFG_PHYIF (UTMI_PHYIF_16_BIT);
    Register |= DWC3_GUSB2PHYCFG_USBTRDTIM (USBTRDTIM_UTMI_16_BIT);
  } else {
    Register |= DWC3_GUSB2PHYCFG_PHYIF (UTMI_PHYIF_8_BIT);
    Register |= DWC3_GUSB2PHYCFG_USBTRDTIM (USBTRDTIM_UTMI_8_BIT);
  }

  Register &= ~(DWC3_GUSB2PHYCFG_SUSPHY | DWC3_GUSB2PHYCFG_ENBLSLPM);

  if (!Dev->Platform.Usb2FreeClockExists) {
    Register &= ~DWC3_GUSB2PHYCFG_U2_FREECLK_EXISTS;
  }

  MmioWrite32 (Dev->Base + DWC3_GUSB2PHYCFG (0), Register);
}

STATIC
VOID
Ace6XnuDwc3FrameLengthAdjust (IN DWC3_DEV *Dev)
{
  UINT32 Register;

  if (Dev->Platform.FrameLengthAdjustMask == 0) {
    return;
  }

  Register  = MmioRead32 (Dev->Base + DWC3_GFLADJ);
  Register &= ~Dev->Platform.FrameLengthAdjustMask;
  Register |= Dev->Platform.FrameLengthAdjustValue;
  MmioWrite32 (Dev->Base + DWC3_GFLADJ, Register);
}

VOID
Ace6XnuDwc3EventBufferSetup (IN DWC3_DEV *Dev)
{
  Dev->EventPos = 0;

  MmioWrite32 (Dev->Base + DWC3_GEVNTADRLO (0), (UINT32)(Dev->EventBufferPhys & 0xFFFFFFFF));
  MmioWrite32 (Dev->Base + DWC3_GEVNTADRHI (0), (UINT32)(Dev->EventBufferPhys >> 32));
  MmioWrite32 (Dev->Base + DWC3_GEVNTSIZ (0), DWC3_GEVNTSIZ_INTMASK | DWC3_GEVNTSIZ_SIZE (DWC3_EVENT_BUFFER_SIZE));
  MmioWrite32 (Dev->Base + DWC3_GEVNTCOUNT (0), MmioRead32 (Dev->Base + DWC3_GEVNTCOUNT (0)) & DWC3_GEVNTCOUNT_MASK);
}

VOID
Ace6XnuDwc3EventBufferCleanup (IN DWC3_DEV *Dev)
{
  MmioWrite32 (Dev->Base + DWC3_GEVNTADRLO (0), 0);
  MmioWrite32 (Dev->Base + DWC3_GEVNTADRHI (0), 0);
  MmioWrite32 (Dev->Base + DWC3_GEVNTSIZ (0), DWC3_GEVNTSIZ_INTMASK);
  MmioWrite32 (Dev->Base + DWC3_GEVNTCOUNT (0), 0);
}

EFI_STATUS
Ace6XnuDwc3RunStop (
  IN DWC3_DEV *Dev,
  IN BOOLEAN   Run)
{
  UINT32 Register;
  UINT32 Timeout;

  Register = MmioRead32 (Dev->Base + DWC3_DCTL);

  if (Run) {
    Register |= DWC3_DCTL_RUN_STOP;
  } else {
    Register &= ~DWC3_DCTL_RUN_STOP;
  }

  Register &= ~DWC3_DCTL_TSTCTRL_MASK;

  MmioWrite32 (Dev->Base + DWC3_DCTL, Register);

  for (Timeout = 0; Timeout < DWC3_RUNSTOP_TIMEOUT_US; Timeout++) {
    Register = MmioRead32 (Dev->Base + DWC3_DSTS);

    if (Run) {
      if ((Register & DWC3_DSTS_DEVCTRLHLT) == 0) {
        return EFI_SUCCESS;
      }
    } else {
      if ((Register & DWC3_DSTS_DEVCTRLHLT) != 0) {
        return EFI_SUCCESS;
      }
    }

    gBS->Stall (1);
  }

  DEBUG ((EFI_D_ERROR, "DWC3: %a timed out! DSTS = 0x%08x\n", Run ? "Run" : "Stop", Register));

  return EFI_DEVICE_ERROR;
}

EFI_STATUS
Ace6XnuDwc3CoreInit (IN DWC3_DEV *Dev)
{
  EFI_STATUS Status;
  UINT32     Register;
  UINT32     HwParams3;
  UINT8      Index;

  Register = MmioRead32 (Dev->Base + DWC3_GSNPSID);
  if ((Register & DWC3_GSNPSID_MASK) != DWC3_GSNPSID_USB3 &&
      (Register & DWC3_GSNPSID_MASK) != DWC3_GSNPSID_USB31)
  {
    DEBUG ((EFI_D_ERROR, "DWC3: Bad Synopsys ID 0x%08x!\n", Register));
    ASSERT (FALSE);
  }

  Dev->IsUsb31 = (BOOLEAN)((Register & DWC3_GSNPSID_MASK) == DWC3_GSNPSID_USB31);

  Register  = MmioRead32 (Dev->Base + DWC3_GCTL);
  Register &= ~DWC3_GCTL_PRTCAPDIR (DWC3_GCTL_PRTCAP_OTG);
  Register |= DWC3_GCTL_PRTCAPDIR (DWC3_GCTL_PRTCAP_DEVICE);
  MmioWrite32 (Dev->Base + DWC3_GCTL, Register);

  gBS->Stall (100);

  Status = Ace6XnuDwc3SoftReset (Dev);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Ace6XnuDwc3PhyInterfaceSetup (Dev);

  Register  = MmioRead32 (Dev->Base + DWC3_GCTL);
  Register &= ~DWC3_GCTL_SCALEDOWN_MASK;
  Register &= ~DWC3_GCTL_DISSCRAMBLE;
  Register &= ~DWC3_GCTL_GBLHIBERNATIONEN;
  Register |= DWC3_GCTL_DSBLCLKGTNG; // Sun DT: snps,disable-clk-gating
  MmioWrite32 (Dev->Base + DWC3_GCTL, Register);

  Ace6XnuDwc3FrameLengthAdjust (Dev);

  if (Dev->Platform.NumEndpoints != 0) {
    Dev->NumPhysicalEps = Dev->Platform.NumEndpoints;
  } else {
    HwParams3           = MmioRead32 (Dev->Base + DWC3_GHWPARAMS3);
    Dev->NumPhysicalEps = (UINT8)DWC3_GHWPARAMS3_NUM_EPS (HwParams3);
  }

  if (Dev->NumPhysicalEps == 0 || Dev->NumPhysicalEps > DWC3_MAX_PHYSICAL_EP) {
    Dev->NumPhysicalEps = DWC3_MAX_PHYSICAL_EP;
  }

  Ace6XnuDwc3EventBufferSetup (Dev);

  Register  = MmioRead32 (Dev->Base + DWC3_GCTL);
  Register &= ~DWC3_GCTL_PRTCAPDIR (DWC3_GCTL_PRTCAP_OTG);
  Register |= DWC3_GCTL_PRTCAPDIR (DWC3_GCTL_PRTCAP_DEVICE);
  MmioWrite32 (Dev->Base + DWC3_GCTL, Register);

  gBS->Stall (100);

  Register  = MmioRead32 (Dev->Base + DWC3_DCFG);
  Register &= ~DWC3_DCFG_SPEED_MASK;

  switch (Dev->Platform.MaximumSpeed) {
    case UsbBusSpeedSuper:
      Register |= DWC3_DCFG_SUPERSPEED;
      break;
    case UsbBusSpeedFull:
      Register |= DWC3_DCFG_FULLSPEED;
      break;
    default:
      Register |= DWC3_DCFG_HIGHSPEED;
      break;
  }

  // Start out unaddressed
  Register &= ~DWC3_DCFG_DEVADDR_MASK;

  MmioWrite32 (Dev->Base + DWC3_DCFG, Register);

  MmioWrite32 (Dev->Base + DWC3_DEVTEN,
               DWC3_DEVTEN_DISCONNEVTEN  |
               DWC3_DEVTEN_USBRSTEN      |
               DWC3_DEVTEN_CONNECTDONEEN |
               DWC3_DEVTEN_ULSTCNGEN     |
               DWC3_DEVTEN_WKUPEVTEN);

  MmioWrite32 (Dev->Base + DWC3_DALEPENA, 0);

  for (Index = 0; Index < DWC3_MAX_PHYSICAL_EP; Index++) {
    Dev->Endpoints[Index].Enabled         = FALSE;
    Dev->Endpoints[Index].Stalled         = FALSE;
    Dev->Endpoints[Index].TransferStarted = FALSE;
    Dev->Endpoints[Index].PhysEpNum       = Index;
  }

  Dev->Speed     = UsbBusSpeedUnknown;
  Dev->Ep0State  = Ace6XnuDwc3Ep0StateSetup;
  Dev->LinkState = DWC3_LINK_STATE_HS_ON;
  Dev->Suspended = FALSE;

  return EFI_SUCCESS;
}

VOID
Ace6XnuDwc3CoreExit (IN DWC3_DEV *Dev)
{
  UINT32 Register;

  // Mask every Device Event
  MmioWrite32 (Dev->Base + DWC3_DEVTEN, 0);
  MmioWrite32 (Dev->Base + DWC3_DALEPENA, 0);

  Ace6XnuDwc3EventBufferCleanup (Dev);

  // Park PHYs
  Register  = MmioRead32 (Dev->Base + DWC3_GUSB2PHYCFG (0));
  Register |= DWC3_GUSB2PHYCFG_SUSPHY;
  MmioWrite32 (Dev->Base + DWC3_GUSB2PHYCFG (0), Register);

  Register  = MmioRead32 (Dev->Base + DWC3_GUSB3PIPECTL (0));
  Register |= DWC3_GUSB3PIPECTL_SUSPHY;
  MmioWrite32 (Dev->Base + DWC3_GUSB3PIPECTL (0), Register);
}

// ---- Ace6XnuDwc3Endpoint.c (XNU host bindings) ----

STATIC
VOID
Ace6XnuDwc3PushMessage (
  IN DWC3_DEV                  *Dev,
  IN EFI_USBFN_MESSAGE          Message,
  IN EFI_USBFN_MESSAGE_PAYLOAD *Payload OPTIONAL)
{
  UINT32 Next = (Dev->MessageTail + 1) % DWC3_MESSAGE_QUEUE_DEPTH;

  if (Next == Dev->MessageHead) {
    DEBUG ((EFI_D_ERROR, "DWC3: Message Queue Overflow, dropping Message %u!\n", Message));
    return;
  }

  Dev->Messages[Dev->MessageTail].Message = Message;

  if (Payload != NULL) {
    CopyMem (&Dev->Messages[Dev->MessageTail].Payload, Payload, sizeof (EFI_USBFN_MESSAGE_PAYLOAD));
  } else {
    ZeroMem (&Dev->Messages[Dev->MessageTail].Payload, sizeof (EFI_USBFN_MESSAGE_PAYLOAD));
  }

  Dev->MessageTail = Next;
}

BOOLEAN
Ace6XnuDwc3PopMessage (
  IN  DWC3_DEV     *Dev,
  OUT DWC3_MESSAGE *Message)
{
  if (Dev->MessageHead == Dev->MessageTail) {
    return FALSE;
  }

  CopyMem (Message, &Dev->Messages[Dev->MessageHead], sizeof (DWC3_MESSAGE));

  Dev->MessageHead = (Dev->MessageHead + 1) % DWC3_MESSAGE_QUEUE_DEPTH;

  return TRUE;
}

STATIC
VOID
Ace6XnuDwc3PushTransferResult (
  IN DWC3_DEV                *Dev,
  IN UINT8                    PhysEpNum,
  IN UINTN                    BytesTransferred,
  IN EFI_USBFN_TRANSFER_STATUS Status)
{
  EFI_USBFN_MESSAGE_PAYLOAD Payload;
  DWC3_ENDPOINT            *Endpoint = &Dev->Endpoints[PhysEpNum];
  BOOLEAN                   IsIn     = (PhysEpNum & 1) != 0;

  ZeroMem (&Payload, sizeof (Payload));

  Payload.utr.BytesTransferred = BytesTransferred;
  Payload.utr.TransferStatus   = Status;
  Payload.utr.EndpointIndex    = (UINT8)(PhysEpNum >> 1);
  Payload.utr.Direction        = IsIn ? EfiUsbEndpointDirectionDeviceTx : EfiUsbEndpointDirectionDeviceRx;
  Payload.utr.Buffer           = Endpoint->TransferBuffer;

  Ace6XnuDwc3PushMessage (Dev, IsIn ? EfiUsbMsgEndpointStatusChangedTx : EfiUsbMsgEndpointStatusChangedRx, &Payload);
}

EFI_STATUS
Ace6XnuDwc3SendEpCommand (
  IN  DWC3_DEV *Dev,
  IN  UINT8     PhysEpNum,
  IN  UINT32    Command,
  IN  UINT32    Param0,
  IN  UINT32    Param1,
  IN  UINT32    Param2,
  OUT UINT32   *CommandRegister OPTIONAL)
{
  UINTN  DepBase = DWC3_DEP_BASE (PhysEpNum);
  UINT32 Register;
  UINT32 Timeout;
  UINT32 CommandStatus;

  MmioWrite32 (Dev->Base + DepBase + DWC3_DEPCMDPAR0, Param0);
  MmioWrite32 (Dev->Base + DepBase + DWC3_DEPCMDPAR1, Param1);
  MmioWrite32 (Dev->Base + DepBase + DWC3_DEPCMDPAR2, Param2);

  MmioWrite32 (Dev->Base + DepBase + DWC3_DEPCMD, Command | DWC3_DEPCMD_CMDACT);

  for (Timeout = 0; Timeout < DWC3_CMD_TIMEOUT_US; Timeout++) {
    Register = MmioRead32 (Dev->Base + DepBase + DWC3_DEPCMD);

    if ((Register & DWC3_DEPCMD_CMDACT) == 0) {
      CommandStatus = DWC3_DEPCMD_STATUS (Register);

      if (CommandRegister != NULL) {
        *CommandRegister = Register;
      }

      if (CommandStatus != 0) {
        DEBUG ((EFI_D_ERROR, "DWC3: Endpoint Command 0x%x on Physical EP %u failed with Status %u!\n", DWC3_DEPCMD_CMD (Command), PhysEpNum, CommandStatus));
        return EFI_DEVICE_ERROR;
      }

      return EFI_SUCCESS;
    }

    gBS->Stall (1);
  }

  DEBUG ((EFI_D_ERROR, "DWC3: Endpoint Command 0x%x on Physical EP %u timed out!\n", DWC3_DEPCMD_CMD (Command), PhysEpNum));

  return EFI_TIMEOUT;
}

STATIC
EFI_STATUS
Ace6XnuDwc3StartConfig (IN DWC3_DEV *Dev)
{
  EFI_STATUS Status;
  UINT8      Index;

  Status = Ace6XnuDwc3SendEpCommand (Dev, DWC3_EP0_OUT, DWC3_DEPCMD_DEPSTARTCFG, 0, 0, 0, NULL);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  for (Index = 0; Index < Dev->NumPhysicalEps; Index++) {
    Status = Ace6XnuDwc3SendEpCommand (Dev, Index, DWC3_DEPCMD_SETTRANSFRESOURCE, DWC3_DEPXFERCFG_NUM_XFER_RES (1), 0, 0, NULL);
    if (EFI_ERROR (Status)) {
      return Status;
    }
  }

  return EFI_SUCCESS;
}

STATIC
VOID
Ace6XnuDwc3InitTrbRing (IN DWC3_ENDPOINT *Endpoint)
{
  DWC3_TRB *Link;

  ZeroMem (Endpoint->TrbPool, sizeof (DWC3_TRB) * DWC3_TRB_PER_EP);

  Link = &Endpoint->TrbPool[DWC3_TRB_PER_EP - 1];

  Link->BufferPtrLow  = (UINT32)(Endpoint->TrbPoolPhys & 0xFFFFFFFF);
  Link->BufferPtrHigh = (UINT32)(Endpoint->TrbPoolPhys >> 32);
  Link->Size          = 0;
  Link->Control       = DWC3_TRBCTL_LINK_TRB | DWC3_TRB_CTRL_HWO;
}

EFI_STATUS
Ace6XnuDwc3EnableEndpoint (
  IN DWC3_DEV *Dev,
  IN UINT8     PhysEpNum,
  IN UINT8     EpType,
  IN UINT16    MaxPacketSize,
  IN BOOLEAN   Modify)
{
  DWC3_ENDPOINT *Endpoint = &Dev->Endpoints[PhysEpNum];
  EFI_STATUS     Status;
  UINT32         Param0;
  UINT32         Param1;
  UINT32         Register;

  if (PhysEpNum >= Dev->NumPhysicalEps) {
    return EFI_INVALID_PARAMETER;
  }

  if (PhysEpNum == DWC3_EP0_OUT && !Modify) {
    Status = Ace6XnuDwc3StartConfig (Dev);
    if (EFI_ERROR (Status)) {
      return Status;
    }
  }

  Param0 = DWC3_DEPCFG_EP_TYPE (EpType) | DWC3_DEPCFG_MAX_PACKET_SIZE (MaxPacketSize);
  Param0 |= Modify ? DWC3_DEPCFG_ACTION_MODIFY : DWC3_DEPCFG_ACTION_INIT;

  if ((PhysEpNum & 1) != 0) {
    Param0 |= DWC3_DEPCFG_FIFO_NUMBER (PhysEpNum >> 1);
  }

  Param1 = DWC3_DEPCFG_EP_NUMBER (PhysEpNum);

  if (EpType == DWC3_DEPCMD_TYPE_CONTROL) {
    Param1 |= DWC3_DEPCFG_XFER_COMPLETE_EN | DWC3_DEPCFG_XFER_NOT_READY_EN;
  } else {
    Param1 |= DWC3_DEPCFG_XFER_COMPLETE_EN | DWC3_DEPCFG_XFER_IN_PROGRESS_EN;
  }

  Status = Ace6XnuDwc3SendEpCommand (Dev, PhysEpNum, DWC3_DEPCMD_SETEPCONFIG, Param0, Param1, 0, NULL);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Endpoint->PhysEpNum     = PhysEpNum;
  Endpoint->EpType        = EpType;
  Endpoint->MaxPacketSize = MaxPacketSize;

  if (Modify) {
    return EFI_SUCCESS;
  }

  Register  = MmioRead32 (Dev->Base + DWC3_DALEPENA);
  Register |= DWC3_DALEPENA_EP (PhysEpNum);
  MmioWrite32 (Dev->Base + DWC3_DALEPENA, Register);

  Endpoint->Enabled         = TRUE;
  Endpoint->Stalled         = FALSE;
  Endpoint->TransferStarted = FALSE;
  Endpoint->ResourceIndex   = 0;

  if (EpType != DWC3_DEPCMD_TYPE_CONTROL) {
    Ace6XnuDwc3InitTrbRing (Endpoint);
  }

  return EFI_SUCCESS;
}

VOID
Ace6XnuDwc3DisableEndpoint (
  IN DWC3_DEV *Dev,
  IN UINT8     PhysEpNum)
{
  DWC3_ENDPOINT *Endpoint = &Dev->Endpoints[PhysEpNum];
  UINT32         Register;

  if (!Endpoint->Enabled) {
    return;
  }

  Ace6XnuDwc3EndTransfer (Dev, PhysEpNum);

  Register  = MmioRead32 (Dev->Base + DWC3_DALEPENA);
  Register &= ~DWC3_DALEPENA_EP (PhysEpNum);
  MmioWrite32 (Dev->Base + DWC3_DALEPENA, Register);

  Endpoint->Enabled         = FALSE;
  Endpoint->TransferStarted = FALSE;
  Endpoint->TransferBuffer  = NULL;
}

EFI_STATUS
Ace6XnuDwc3StartTransfer (
  IN DWC3_DEV *Dev,
  IN UINT8     PhysEpNum,
  IN UINT64    BufferPhys,
  IN UINT32    Length,
  IN UINT32    TrbType)
{
  DWC3_ENDPOINT *Endpoint = &Dev->Endpoints[PhysEpNum];
  DWC3_TRB      *Trb      = &Endpoint->TrbPool[0];
  DWC3_TRB      *Zlp      = &Endpoint->TrbPool[1];
  EFI_STATUS     Status   = EFI_DEVICE_ERROR;
  UINT32         CommandRegister;
  BOOLEAN        NeedZlp;
  UINT32         Attempt;

  NeedZlp = (BOOLEAN)(Endpoint->ZeroLengthTermination &&
                      (PhysEpNum & 1) != 0 &&
                      TrbType == DWC3_TRBCTL_NORMAL &&
                      Length != 0 &&
                      Endpoint->MaxPacketSize != 0 &&
                      (Length % Endpoint->MaxPacketSize) == 0);

  Trb->BufferPtrLow  = (UINT32)(BufferPhys & 0xFFFFFFFF);
  Trb->BufferPtrHigh = (UINT32)(BufferPhys >> 32);
  Trb->Size          = DWC3_TRB_SIZE_LENGTH (Length);
  Trb->Control       = TrbType | DWC3_TRB_CTRL_HWO | DWC3_TRB_CTRL_ISP_IMI;

  if (NeedZlp) {
    Trb->Control |= DWC3_TRB_CTRL_CHN;

    Zlp->BufferPtrLow  = (UINT32)(BufferPhys & 0xFFFFFFFF);
    Zlp->BufferPtrHigh = (UINT32)(BufferPhys >> 32);
    Zlp->Size          = 0;
    Zlp->Control       = TrbType | DWC3_TRB_CTRL_HWO | DWC3_TRB_CTRL_ISP_IMI |
                         DWC3_TRB_CTRL_IOC | DWC3_TRB_CTRL_LST;
  } else {
    Trb->Control |= DWC3_TRB_CTRL_IOC | DWC3_TRB_CTRL_LST;
  }

  for (Attempt = 0; Attempt < DWC3_START_XFER_ATTEMPTS; Attempt++) {
    if (Attempt != 0) {
      gBS->Stall (200);

      Ace6XnuDwc3EndTransfer (Dev, PhysEpNum);

      Trb->BufferPtrLow  = (UINT32)(BufferPhys & 0xFFFFFFFF);
      Trb->BufferPtrHigh = (UINT32)(BufferPhys >> 32);
      Trb->Size          = DWC3_TRB_SIZE_LENGTH (Length);
      Trb->Control       = TrbType | DWC3_TRB_CTRL_HWO | DWC3_TRB_CTRL_ISP_IMI;

      if (NeedZlp) {
        Trb->Control |= DWC3_TRB_CTRL_CHN;

        Zlp->BufferPtrLow  = (UINT32)(BufferPhys & 0xFFFFFFFF);
        Zlp->BufferPtrHigh = (UINT32)(BufferPhys >> 32);
        Zlp->Size          = 0;
        Zlp->Control       = TrbType | DWC3_TRB_CTRL_HWO | DWC3_TRB_CTRL_ISP_IMI |
                             DWC3_TRB_CTRL_IOC | DWC3_TRB_CTRL_LST;
      } else {
        Trb->Control |= DWC3_TRB_CTRL_IOC | DWC3_TRB_CTRL_LST;
      }
    }

    Status = Ace6XnuDwc3SendEpCommand (Dev, PhysEpNum, DWC3_DEPCMD_STARTTRANSFER,
                                (UINT32)(Endpoint->TrbPoolPhys >> 32),
                                (UINT32)(Endpoint->TrbPoolPhys & 0xFFFFFFFF),
                                0, &CommandRegister);
    if (!EFI_ERROR (Status)) {
      break;
    }
  }

  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "DWC3: STARTTRANSFER failed on Physical EP %u, TrbType 0x%x Len %u RscIdx %u Ep0State %u\n",
            PhysEpNum, TrbType, Length, Endpoint->ResourceIndex, Dev->Ep0State));
    Trb->Control = 0;
    return Status;
  }

  Endpoint->ResourceIndex   = (UINT8)DWC3_DEPCMD_GET_RSC_IDX (CommandRegister);
  Endpoint->TransferStarted = TRUE;

  return EFI_SUCCESS;
}

VOID
Ace6XnuDwc3EndTransfer (
  IN DWC3_DEV *Dev,
  IN UINT8     PhysEpNum)
{
  DWC3_ENDPOINT *Endpoint = &Dev->Endpoints[PhysEpNum];
  UINT32         Command;

  if (Endpoint->ResourceIndex == 0) {
    Endpoint->TransferStarted = FALSE;
    return;
  }

  Command = DWC3_DEPCMD_ENDTRANSFER | DWC3_DEPCMD_HIPRI_FORCERM | DWC3_DEPCMD_CMDIOC;
  Command |= DWC3_DEPCMD_PARAM (Endpoint->ResourceIndex);

  Ace6XnuDwc3SendEpCommand (Dev, PhysEpNum, Command, 0, 0, 0, NULL);

  gBS->Stall (100);

  Endpoint->ResourceIndex      = 0;
  Endpoint->TransferStarted    = FALSE;
  Endpoint->TrbPool[0].Control = 0;
  Endpoint->TrbPool[1].Control = 0;
}

EFI_STATUS
Ace6XnuDwc3SetHalt (
  IN DWC3_DEV *Dev,
  IN UINT8     PhysEpNum,
  IN BOOLEAN   Stall)
{
  DWC3_ENDPOINT *Endpoint = &Dev->Endpoints[PhysEpNum];
  EFI_STATUS     Status;

  if (Stall) {
    Status = Ace6XnuDwc3SendEpCommand (Dev, PhysEpNum, DWC3_DEPCMD_SETSTALL, 0, 0, 0, NULL);
  } else {
    Status = Ace6XnuDwc3SendEpCommand (Dev, PhysEpNum, DWC3_DEPCMD_CLEARSTALL, 0, 0, 0, NULL);
  }

  if (!EFI_ERROR (Status)) {
    Endpoint->Stalled = Stall;
  }

  return Status;
}

VOID
Ace6XnuDwc3Ep0OutStart (IN DWC3_DEV *Dev)
{
  Dev->Ep0State         = Ace6XnuDwc3Ep0StateSetup;
  Dev->Ep0StatusStarted = FALSE;
  Dev->Ep0Bounced       = FALSE;

  Ace6XnuDwc3EndTransfer (Dev, DWC3_EP0_IN);
  Ace6XnuDwc3EndTransfer (Dev, DWC3_EP0_OUT);
  Ace6XnuDwc3StartTransfer (Dev, DWC3_EP0_OUT, Dev->Ep0BufferPhys, 8, DWC3_TRBCTL_CONTROL_SETUP);
}

VOID
Ace6XnuDwc3Ep0ResetState (IN DWC3_DEV *Dev)
{
  Dev->Ep0State         = Ace6XnuDwc3Ep0StateSetup;
  Dev->Ep0StatusStarted = FALSE;
  Dev->Ep0Bounced       = FALSE;

  Ace6XnuDwc3EndTransfer (Dev, DWC3_EP0_IN);
}

VOID
Ace6XnuDwc3Ep0StallAndRestart (IN DWC3_DEV *Dev)
{
  Ace6XnuDwc3SetHalt (Dev, DWC3_EP0_OUT, TRUE);

  Dev->Endpoints[DWC3_EP0_OUT].Stalled = FALSE;
  Dev->Endpoints[DWC3_EP0_IN].Stalled  = FALSE;

  Ace6XnuDwc3Ep0OutStart (Dev);
}

STATIC
VOID
Ace6XnuDwc3ResetNonControlEndpoints (IN DWC3_DEV *Dev)
{
  DWC3_ENDPOINT *Endpoint;
  UINT8          Index;

  for (Index = DWC3_EP0_IN + 1; Index < Dev->NumPhysicalEps; Index++) {
    Endpoint = &Dev->Endpoints[Index];

    if (!Endpoint->Enabled) {
      continue;
    }

    if (Endpoint->TransferStarted) {
      Ace6XnuDwc3EndTransfer (Dev, Index);
      Ace6XnuDwc3PushTransferResult (Dev, Index, 0, UsbTransferStatusAborted);
      Endpoint->TransferBuffer = NULL;
    }

    Ace6XnuDwc3EnableEndpoint (Dev, Index, Endpoint->EpType, Endpoint->MaxPacketSize, FALSE);
  }
}

STATIC
BOOLEAN
Ace6XnuDwc3Ep0HandleStandardRequest (IN DWC3_DEV *Dev)
{
  EFI_USB_DEVICE_REQUEST *Request = &Dev->SetupPacket;
  UINT32                  Register;
  UINT8                   Address;

  if ((Request->RequestType & (0x03 << 5)) != USB_REQ_TYPE_STANDARD) {
    return FALSE;
  }

  switch (Request->Request) {
    case USB_REQ_SET_ADDRESS:
      Address = (UINT8)(Request->Value & 0x7F);

      Register  = MmioRead32 (Dev->Base + DWC3_DCFG);
      Register &= ~DWC3_DCFG_DEVADDR_MASK;
      Register |= DWC3_DCFG_DEVADDR (Address);
      MmioWrite32 (Dev->Base + DWC3_DCFG, Register);

      return TRUE;

    case USB_REQ_SET_CONFIG:
    case USB_REQ_SET_INTERFACE:
      Ace6XnuDwc3ResetNonControlEndpoints (Dev);

      return FALSE;

    default:
      return FALSE;
  }
}

STATIC
VOID
Ace6XnuDwc3Ep0HandleSetup (IN DWC3_DEV *Dev)
{
  EFI_USBFN_MESSAGE_PAYLOAD Payload;

  CopyMem (&Dev->SetupPacket, Dev->Ep0Buffer, sizeof (EFI_USB_DEVICE_REQUEST));

  Dev->ThreeStageSetup = (BOOLEAN)(Dev->SetupPacket.Length != 0);
  Dev->Ep0ExpectIn     = (BOOLEAN)((Dev->SetupPacket.RequestType & USB_ENDPOINT_DIR_IN) != 0);

  if (Ace6XnuDwc3Ep0HandleStandardRequest (Dev)) {
    Dev->Ep0State = Ace6XnuDwc3Ep0StateStatus;
    return;
  }

  Dev->Ep0State = Dev->ThreeStageSetup ? Ace6XnuDwc3Ep0StateData : Ace6XnuDwc3Ep0StateStatus;

  ZeroMem (&Payload, sizeof (Payload));
  CopyMem (&Payload.udr, &Dev->SetupPacket, sizeof (EFI_USB_DEVICE_REQUEST));

  Ace6XnuDwc3PushMessage (Dev, EfiUsbMsgSetupPacket, &Payload);
}

STATIC
VOID
Ace6XnuDwc3Ep0StartStatus (
  IN DWC3_DEV *Dev,
  IN UINT8     PhysEpNum)
{
  UINT32 TrbType = Dev->ThreeStageSetup ? DWC3_TRBCTL_CONTROL_STATUS3 : DWC3_TRBCTL_CONTROL_STATUS2;

  if (Dev->Ep0StatusStarted) {
    return;
  }

  if (Dev->Ep0State == Ace6XnuDwc3Ep0StateSetup) {
    return;
  }

  Dev->Ep0State         = Ace6XnuDwc3Ep0StateStatus;
  Dev->Ep0StatusStarted = TRUE;

  Ace6XnuDwc3EndTransfer (Dev, PhysEpNum);
  Ace6XnuDwc3StartTransfer (Dev, PhysEpNum, Dev->Ep0BufferPhys, 0, TrbType);
}

STATIC
UINTN
Ace6XnuDwc3TrbBytesTransferred (IN DWC3_ENDPOINT *Endpoint)
{
  UINT32 Remaining = DWC3_TRB_SIZE_LENGTH (Endpoint->TrbPool[0].Size);

  if (Remaining > Endpoint->TransferTrbLength) {
    return 0;
  }

  return Endpoint->TransferTrbLength - Remaining;
}

STATIC
VOID
Ace6XnuDwc3HandleEp0Event (
  IN DWC3_DEV *Dev,
  IN UINT8     PhysEpNum,
  IN UINT8     EventType,
  IN UINT8     EventStatus)
{
  DWC3_ENDPOINT *Endpoint = &Dev->Endpoints[PhysEpNum];
  UINTN          Transferred;

  switch (EventType) {
    case DWC3_DEPEVT_XFERCOMPLETE:
      Endpoint->TransferStarted = FALSE;

      switch (Dev->Ep0State) {
        case Ace6XnuDwc3Ep0StateSetup:
          Ace6XnuDwc3Ep0HandleSetup (Dev);
          break;

        case Ace6XnuDwc3Ep0StateData:
          Transferred = Ace6XnuDwc3TrbBytesTransferred (Endpoint);

          if (Dev->Ep0Bounced) {
            if (Transferred > Dev->Ep0BounceLength) {
              Transferred = Dev->Ep0BounceLength;
            }

            if (Dev->Ep0BounceTarget != NULL && Transferred != 0) {
              CopyMem (Dev->Ep0BounceTarget, Dev->Ep0Buffer, Transferred);
            }

            Dev->Ep0Bounced = FALSE;
          }

          Ace6XnuDwc3PushTransferResult (Dev, PhysEpNum, Transferred, UsbTransferStatusComplete);
          Endpoint->TransferBuffer = NULL;
          break;

        case Ace6XnuDwc3Ep0StateStatus:
          Ace6XnuDwc3Ep0OutStart (Dev);
          break;

        default:
          break;
      }

      break;

    case DWC3_DEPEVT_XFERNOTREADY:
      switch (DEPEVT_STATUS_CONTROL_PHASE (EventStatus)) {
        case DEPEVT_STATUS_CONTROL_DATA:
          if ((PhysEpNum == DWC3_EP0_IN) != Dev->Ep0ExpectIn) {
            DEBUG ((EFI_D_ERROR, "DWC3: Unexpected Direction for the EP0 Data Stage!\n"));
            Ace6XnuDwc3EndTransfer (Dev, Dev->Ep0ExpectIn ? DWC3_EP0_IN : DWC3_EP0_OUT);
            Ace6XnuDwc3Ep0StallAndRestart (Dev);
          }

          break;

        case DEPEVT_STATUS_CONTROL_STATUS:
          Ace6XnuDwc3Ep0StartStatus (Dev, PhysEpNum);
          break;

        default:
          break;
      }

      break;

    default:
      break;
  }
}

STATIC
VOID
Ace6XnuDwc3HandleEpEvent (
  IN DWC3_DEV *Dev,
  IN UINT32    Event)
{
  UINT8          PhysEpNum   = (UINT8)DWC3_DEPEVT_EPNUMBER (Event);
  UINT8          EventType   = (UINT8)DWC3_DEPEVT_TYPE (Event);
  UINT8          EventStatus = (UINT8)DWC3_DEPEVT_STATUS (Event);
  DWC3_ENDPOINT *Endpoint;
  UINTN          Transferred;

  if (PhysEpNum >= DWC3_MAX_PHYSICAL_EP) {
    return;
  }

  Endpoint = &Dev->Endpoints[PhysEpNum];

  if (PhysEpNum <= DWC3_EP0_IN) {
    Ace6XnuDwc3HandleEp0Event (Dev, PhysEpNum, EventType, EventStatus);
    return;
  }

  switch (EventType) {
    case DWC3_DEPEVT_XFERCOMPLETE:
    case DWC3_DEPEVT_XFERINPROGRESS:
      if (!Endpoint->TransferStarted) {
        break;
      }

      if ((Endpoint->TrbPool[0].Control & DWC3_TRB_CTRL_HWO) != 0) {
        break;
      }

      Endpoint->TransferStarted = FALSE;
      Endpoint->ResourceIndex   = 0;

      Transferred = Ace6XnuDwc3TrbBytesTransferred (Endpoint);

      if ((PhysEpNum & 1) == 0 && Endpoint->TransferBuffer != NULL && Endpoint->TransferTrbLength != 0) {
        InvalidateDataCacheRange (Endpoint->TransferBuffer, Endpoint->TransferTrbLength);
      }

      Ace6XnuDwc3PushTransferResult (Dev, PhysEpNum, Transferred,
                              (EventStatus & DEPEVT_STATUS_BUSERR) ? UsbTransferStatusAborted : UsbTransferStatusComplete);

      Endpoint->TransferBuffer = NULL;
      break;

    case DWC3_DEPEVT_XFERNOTREADY:
      break;

    default:
      break;
  }
}

STATIC
VOID
Ace6XnuDwc3HandleDeviceEvent (
  IN DWC3_DEV *Dev,
  IN UINT32    Event)
{
  UINT8                     EventType = (UINT8)DWC3_DEVT_TYPE (Event);
  UINT16                    EventInfo = (UINT16)DWC3_DEVT_INFO (Event);
  EFI_USBFN_MESSAGE_PAYLOAD Payload;
  UINT32                    Register;
  UINT16                    Ep0MaxPacket;
  UINT16                    BulkMaxPacket;
  UINT8                     Index;
  BOOLEAN                   Suspended;
  BOOLEAN                   Ep0Rearm;

  ZeroMem (&Payload, sizeof (Payload));

  switch (EventType) {
    case DWC3_DEVICE_EVENT_DISCONNECT:
      Dev->Speed = UsbBusSpeedUnknown;

      Ace6XnuDwc3PushMessage (Dev, EfiUsbMsgBusEventDetach, NULL);
      break;

    case DWC3_DEVICE_EVENT_RESET:
      Register  = MmioRead32 (Dev->Base + DWC3_DCTL);
      Register &= ~DWC3_DCTL_TSTCTRL_MASK;
      MmioWrite32 (Dev->Base + DWC3_DCTL, Register);

      for (Index = 0; Index < Dev->NumPhysicalEps; Index++) {
        if (Dev->Endpoints[Index].Enabled && Dev->Endpoints[Index].Stalled) {
          Ace6XnuDwc3SetHalt (Dev, Index, FALSE);
        }
      }

      Register  = MmioRead32 (Dev->Base + DWC3_DCFG);
      Register &= ~DWC3_DCFG_DEVADDR_MASK;
      MmioWrite32 (Dev->Base + DWC3_DCFG, Register);

      for (Index = DWC3_EP0_IN + 1; Index < Dev->NumPhysicalEps; Index++) {
        if (Dev->Endpoints[Index].Enabled) {
          Ace6XnuDwc3EndTransfer (Dev, Index);
          Dev->Endpoints[Index].TransferBuffer = NULL;
        }
      }

      Dev->LinkState = DWC3_LINK_STATE_HS_ON;
      Dev->Suspended = FALSE;

      Ace6XnuDwc3Ep0ResetState (Dev);

      Ace6XnuDwc3PushMessage (Dev, EfiUsbMsgBusEventReset, NULL);
      break;

    case DWC3_DEVICE_EVENT_CONNECT_DONE:
      Register = MmioRead32 (Dev->Base + DWC3_DSTS) & DWC3_DSTS_CONNECTSPD;

      switch (Register) {
        case DWC3_DSTS_SUPERSPEED_PLUS:
        case DWC3_DSTS_SUPERSPEED:
          Dev->Speed   = UsbBusSpeedSuper;
          Ep0MaxPacket = 512;
          break;
        case DWC3_DSTS_HIGHSPEED:
          Dev->Speed   = UsbBusSpeedHigh;
          Ep0MaxPacket = 64;
          break;
        case DWC3_DSTS_FULLSPEED:
          Dev->Speed   = UsbBusSpeedFull;
          Ep0MaxPacket = 64;
          break;
        default:
          Dev->Speed   = UsbBusSpeedLow;
          Ep0MaxPacket = 8;
          break;
      }

      Ep0Rearm = (BOOLEAN)(!Dev->Endpoints[DWC3_EP0_OUT].TransferStarted);

      Ace6XnuDwc3EnableEndpoint (Dev, DWC3_EP0_OUT, DWC3_DEPCMD_TYPE_CONTROL, Ep0MaxPacket, (BOOLEAN)!Ep0Rearm);
      Ace6XnuDwc3EnableEndpoint (Dev, DWC3_EP0_IN, DWC3_DEPCMD_TYPE_CONTROL, Ep0MaxPacket, (BOOLEAN)!Ep0Rearm);

      BulkMaxPacket = (UINT16)((Dev->Speed >= UsbBusSpeedHigh) ? 512 : 64);

      for (Index = DWC3_EP0_IN + 1; Index < Dev->NumPhysicalEps; Index++) {
        if (!Dev->Endpoints[Index].Enabled) {
          continue;
        }

        Ace6XnuDwc3EnableEndpoint (Dev, Index, Dev->Endpoints[Index].EpType, BulkMaxPacket, FALSE);
      }

      if (Ep0Rearm) {
        Ace6XnuDwc3Ep0OutStart (Dev);
      }

      Payload.ubs = Dev->Speed;
      Ace6XnuDwc3PushMessage (Dev, EfiUsbMsgBusEventSpeed, &Payload);
      break;

    case DWC3_DEVICE_EVENT_LINK_STATUS_CHANGE:
      EventInfo &= DWC3_LINK_STATE_MASK;

      if (EventInfo == Dev->LinkState) {
        break;
      }

      Dev->LinkState = (UINT8)EventInfo;

      if (Dev->Speed == UsbBusSpeedSuper) {
        Suspended = (BOOLEAN)(EventInfo == DWC3_LINK_STATE_U3);
      } else {
        Suspended = (BOOLEAN)(EventInfo == DWC3_LINK_STATE_HS_SUSPEND ||
                              EventInfo == DWC3_LINK_STATE_HS_EARLY_SUSPEND);
      }

      if (Suspended != Dev->Suspended) {
        Dev->Suspended = Suspended;
        Ace6XnuDwc3PushMessage (Dev, Suspended ? EfiUsbMsgBusEventSuspend : EfiUsbMsgBusEventResume, NULL);
      }

      break;

    case DWC3_DEVICE_EVENT_WAKEUP:
      Ace6XnuDwc3PushMessage (Dev, EfiUsbMsgBusEventResume, NULL);
      break;

    case DWC3_DEVICE_EVENT_OVERFLOW:
      DEBUG ((EFI_D_ERROR, "DWC3: Event Buffer Overflow!\n"));
      break;

    default:
      break;
  }
}

EFI_STATUS
Ace6XnuDwc3ProcessEvents (IN DWC3_DEV *Dev)
{
  UINT32 Count;
  UINT32 Event;

  Count = MmioRead32 (Dev->Base + DWC3_GEVNTCOUNT (0)) & DWC3_GEVNTCOUNT_MASK;
  if (Count == 0) {
    return EFI_NOT_READY;
  }

  while (Count >= sizeof (UINT32)) {
    CopyMem (&Event, Dev->EventBuffer + Dev->EventPos, sizeof (UINT32));

    Dev->EventPos = (Dev->EventPos + sizeof (UINT32)) % DWC3_EVENT_BUFFER_SIZE;
    Count        -= sizeof (UINT32);

    MmioWrite32 (Dev->Base + DWC3_GEVNTCOUNT (0), sizeof (UINT32));

    UsbfnPlatformEvent (Event);
    if (Dev->EventTraceBudget != 0) {
      Dev->EventTraceBudget--;
    }

    if (DWC3_EVENT_IS_ENDPOINT (Event)) {
      Ace6XnuDwc3HandleEpEvent (Dev, Event);
    } else if (DWC3_DEVT_CATEGORY (Event) == DWC3_EVENT_TYPE_DEV) {
      Ace6XnuDwc3HandleDeviceEvent (Dev, Event);
    } else {
      DEBUG ((EFI_D_ERROR, "DWC3: Unknown Event 0x%08x\n", Event));
    }

    if (Dev->MessageHead != Dev->MessageTail) {
      break;
    }
  }

  return EFI_SUCCESS;
}

// ---- UsbfnAce6XnuDwc3Dxe.c (XNU host bindings) ----

STATIC CHAR16 mManufacturerName[] = u"HakiOS";
STATIC CHAR16 mProductName[]      = u"Ace6 XNU USB debug";
STATIC CHAR16 mSerialNumber[]     = u"ACE6XNU01";

STATIC
EFI_STATUS
Ace6XnuDwc3ValidateEndpoint (
  IN  DWC3_DEV                     *Dev,
  IN  UINT8                         EndpointIndex,
  IN  EFI_USBFN_ENDPOINT_DIRECTION  Direction,
  OUT UINT8                        *PhysEpNum)
{
  UINT8 Phys;

  if (Direction != EfiUsbEndpointDirectionDeviceRx && Direction != EfiUsbEndpointDirectionDeviceTx) {
    return EFI_INVALID_PARAMETER;
  }

  if (EndpointIndex >= DWC3_MAX_LOGICAL_EP) {
    return EFI_INVALID_PARAMETER;
  }

  Phys = DWC3_PHYS_EP (EndpointIndex, Direction);

  if (Phys >= Dev->NumPhysicalEps) {
    return EFI_INVALID_PARAMETER;
  }

  *PhysEpNum = Phys;

  return EFI_SUCCESS;
}

STATIC
UINT16
Ace6XnuDwc3MaxPacketSizeForSpeed (
  IN EFI_USB_ENDPOINT_TYPE EndpointType,
  IN EFI_USB_BUS_SPEED     BusSpeed)
{
  if (EndpointType == UsbEndpointControl) {
    switch (BusSpeed) {
      case UsbBusSpeedLow:
        return 8;
      case UsbBusSpeedSuper:
        return 512;
      default:
        return 64;
    }
  }

  switch (BusSpeed) {
    case UsbBusSpeedSuper:
      return 1024;
    case UsbBusSpeedHigh:
      return 512;
    default:
      return 64;
  }
}

STATIC
BOOLEAN
Ace6XnuDwc3IsLinkDisconnected (IN DWC3_DEV *Dev)
{
  if (!Dev->Started) {
    return TRUE;
  }

  // Hacky, ideally we talk to whatever PD controller is here to check VBUS and cable state.
  return (BOOLEAN)(DWC3_DSTS_USBLNKST (MmioRead32 (Dev->Base + DWC3_DSTS)) == DWC3_LINK_STATE_SS_DIS);
}

STATIC
EFI_STATUS
EFIAPI
Ace6XnuDwc3DetectPort (
  IN  EFI_USBFN_IO_PROTOCOL *This,
  OUT EFI_USBFN_PORT_TYPE   *PortType)
{
  DWC3_DEV *Dev;

  if (This == NULL || PortType == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Dev = DWC3_DEV_FROM_PROTOCOL (This);

  if (!UsbfnPlatformIsVbusPresent () || Ace6XnuDwc3IsLinkDisconnected (Dev)) {
    *PortType = EfiUsbUnknownPort;
    return EFI_SUCCESS;
  }

  if (Dev->Started && Dev->Speed != UsbBusSpeedUnknown) {
    *PortType = EfiUsbStandardDownstreamPort;
  } else {
    *PortType = EfiUsbUnknownPort;
  }

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
Ace6XnuDwc3ConfigureEnableEndpoints (
  IN  EFI_USBFN_IO_PROTOCOL *This,
  OUT EFI_USB_DEVICE_INFO   *DeviceInfo)
{
  DWC3_DEV                    *Dev;
  EFI_STATUS                   Status;
  EFI_USB_CONFIG_INFO         *ConfigInfo;
  EFI_USB_INTERFACE_INFO      *InterfaceInfo;
  EFI_USB_ENDPOINT_DESCRIPTOR *EpDesc;
  UINT8                        Index;
  UINT8                        PhysEpNum;
  UINT8                        EpType;
  UINT16                       MaxPacketSize;

  if (This == NULL || DeviceInfo == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Dev = DWC3_DEV_FROM_PROTOCOL (This);

  if (!Dev->Started) {
    return EFI_NOT_READY;
  }

  if (DeviceInfo->ConfigInfoTable == NULL || DeviceInfo->ConfigInfoTable[0] == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  ConfigInfo = DeviceInfo->ConfigInfoTable[0];

  if (ConfigInfo->InterfaceInfoTable == NULL || ConfigInfo->InterfaceInfoTable[0] == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  InterfaceInfo = ConfigInfo->InterfaceInfoTable[0];

  if (InterfaceInfo->InterfaceDescriptor == NULL || InterfaceInfo->EndpointDescriptorTable == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  MaxPacketSize = Ace6XnuDwc3MaxPacketSizeForSpeed (UsbEndpointControl, Dev->Platform.MaximumSpeed);

  Status = Ace6XnuDwc3EnableEndpoint (Dev, DWC3_EP0_OUT, DWC3_DEPCMD_TYPE_CONTROL, MaxPacketSize, FALSE);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "DWC3: Failed to configure EP0 OUT! Status = %r\n", Status));
    return Status;
  }

  Status = Ace6XnuDwc3EnableEndpoint (Dev, DWC3_EP0_IN, DWC3_DEPCMD_TYPE_CONTROL, MaxPacketSize, FALSE);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "DWC3: Failed to configure EP0 IN! Status = %r\n", Status));
    return Status;
  }

  for (Index = 0; Index < InterfaceInfo->InterfaceDescriptor->NumEndpoints; Index++) {
    EpDesc = InterfaceInfo->EndpointDescriptorTable[Index];

    if (EpDesc == NULL) {
      continue;
    }

    if ((EpDesc->Attributes & USB_ENDPOINT_TYPE_MASK) != USB_ENDPOINT_BULK) {
      DEBUG ((EFI_D_ERROR, "DWC3: Endpoint 0x%02x is not Bulk!\n", EpDesc->EndpointAddress));
      return EFI_UNSUPPORTED;
    }

    EpType    = DWC3_DEPCMD_TYPE_BULK;
    PhysEpNum = (UINT8)(((EpDesc->EndpointAddress & 0x0F) << 1) |
                        ((EpDesc->EndpointAddress & USB_ENDPOINT_DIR_IN) ? 1 : 0));

    if (PhysEpNum >= Dev->NumPhysicalEps) {
      return EFI_INVALID_PARAMETER;
    }

    MaxPacketSize = Ace6XnuDwc3MaxPacketSizeForSpeed (UsbEndpointBulk, Dev->Platform.MaximumSpeed);

    Status = Ace6XnuDwc3EnableEndpoint (Dev, PhysEpNum, EpType, MaxPacketSize, FALSE);
    if (EFI_ERROR (Status)) {
      DEBUG ((EFI_D_ERROR, "DWC3: Failed to configure Physical EP %u! Status = %r\n", PhysEpNum, Status));
      return Status;
    }
  }

  Ace6XnuDwc3Ep0OutStart (Dev);

  Status = Ace6XnuDwc3RunStop (Dev, TRUE);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
Ace6XnuDwc3GetEndpointMaxPacketSize (
  IN  EFI_USBFN_IO_PROTOCOL *This,
  IN  EFI_USB_ENDPOINT_TYPE  EndpointType,
  IN  EFI_USB_BUS_SPEED      BusSpeed,
  OUT UINT16                *MaxPacketSize)
{
  DWC3_DEV *Dev;

  if (This == NULL || MaxPacketSize == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  if (EndpointType != UsbEndpointControl && EndpointType != UsbEndpointBulk) {
    return EFI_INVALID_PARAMETER;
  }

  Dev = DWC3_DEV_FROM_PROTOCOL (This);

  if (BusSpeed == UsbBusSpeedUnknown) {
    BusSpeed = Dev->Platform.MaximumSpeed;
  } else if (BusSpeed > UsbBusSpeedMaximum) {
    return EFI_INVALID_PARAMETER;
  }

  *MaxPacketSize = Ace6XnuDwc3MaxPacketSizeForSpeed (EndpointType, BusSpeed);

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
Ace6XnuDwc3GetDeviceInfo (
  IN     EFI_USBFN_IO_PROTOCOL    *This,
  IN     EFI_USBFN_DEVICE_INFO_ID  Id,
  IN OUT UINTN                    *BufferSize,
  OUT    VOID                     *Buffer OPTIONAL)
{
  CHAR16 *String;
  UINTN   Size;

  if (This == NULL || BufferSize == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  if (*BufferSize != 0 && Buffer == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  switch (Id) {
    case EfiUsbDeviceInfoSerialNumber:
      String = mSerialNumber;
      break;
    case EfiUsbDeviceInfoManufacturerName:
      String = mManufacturerName;
      break;
    case EfiUsbDeviceInfoProductName:
      String = mProductName;
      break;
    default:
      return EFI_INVALID_PARAMETER;
  }

  Size = StrSize (String);

  if (*BufferSize < Size) {
    *BufferSize = Size;
    return EFI_BUFFER_TOO_SMALL;
  }

  CopyMem (Buffer, String, Size);
  *BufferSize = Size;

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
Ace6XnuDwc3GetVendorIdProductId (
  IN  EFI_USBFN_IO_PROTOCOL *This,
  OUT UINT16                *Vid,
  OUT UINT16                *Pid)
{
  DWC3_DEV *Dev;

  if (This == NULL || Vid == NULL || Pid == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Dev = DWC3_DEV_FROM_PROTOCOL (This);

  *Vid = Dev->Platform.VendorId;
  *Pid = Dev->Platform.ProductId;

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
Ace6XnuDwc3AbortTransfer (
  IN EFI_USBFN_IO_PROTOCOL        *This,
  IN UINT8                         EndpointIndex,
  IN EFI_USBFN_ENDPOINT_DIRECTION  Direction)
{
  DWC3_DEV  *Dev;
  EFI_STATUS Status;
  UINT8      PhysEpNum;

  if (This == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Dev = DWC3_DEV_FROM_PROTOCOL (This);

  Status = Ace6XnuDwc3ValidateEndpoint (Dev, EndpointIndex, Direction, &PhysEpNum);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  if (!Dev->Endpoints[PhysEpNum].Enabled) {
    return EFI_INVALID_PARAMETER;
  }

  Ace6XnuDwc3EndTransfer (Dev, PhysEpNum);

  Dev->Endpoints[PhysEpNum].TransferBuffer = NULL;

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
Ace6XnuDwc3GetEndpointStallState (
  IN     EFI_USBFN_IO_PROTOCOL        *This,
  IN     UINT8                         EndpointIndex,
  IN     EFI_USBFN_ENDPOINT_DIRECTION  Direction,
  IN OUT BOOLEAN                      *State)
{
  DWC3_DEV  *Dev;
  EFI_STATUS Status;
  UINT8      PhysEpNum;

  if (This == NULL || State == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Dev = DWC3_DEV_FROM_PROTOCOL (This);

  Status = Ace6XnuDwc3ValidateEndpoint (Dev, EndpointIndex, Direction, &PhysEpNum);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  *State = Dev->Endpoints[PhysEpNum].Stalled;

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
Ace6XnuDwc3SetEndpointStallState (
  IN     EFI_USBFN_IO_PROTOCOL        *This,
  IN     UINT8                         EndpointIndex,
  IN     EFI_USBFN_ENDPOINT_DIRECTION  Direction,
  IN OUT BOOLEAN                      *State)
{
  DWC3_DEV  *Dev;
  EFI_STATUS Status;
  UINT8      PhysEpNum;

  if (This == NULL || State == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Dev = DWC3_DEV_FROM_PROTOCOL (This);

  Status = Ace6XnuDwc3ValidateEndpoint (Dev, EndpointIndex, Direction, &PhysEpNum);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  if (!Dev->Endpoints[PhysEpNum].Enabled) {
    return EFI_INVALID_PARAMETER;
  }

  if (PhysEpNum <= DWC3_EP0_IN) {
    if (*State) {
      Ace6XnuDwc3Ep0StallAndRestart (Dev);
      return EFI_SUCCESS;
    }

    return EFI_SUCCESS;
  }

  return Ace6XnuDwc3SetHalt (Dev, PhysEpNum, *State);
}

STATIC
EFI_STATUS
EFIAPI
Ace6XnuDwc3EventHandler (
  IN     EFI_USBFN_IO_PROTOCOL     *This,
  OUT    EFI_USBFN_MESSAGE         *Message,
  IN OUT UINTN                     *PayloadSize,
  OUT    EFI_USBFN_MESSAGE_PAYLOAD *Payload)
{
  DWC3_DEV     *Dev;
  DWC3_MESSAGE  Pending;

  if (This == NULL || Message == NULL || PayloadSize == NULL || Payload == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  if (*PayloadSize < sizeof (EFI_USBFN_MESSAGE_PAYLOAD)) {
    *PayloadSize = sizeof (EFI_USBFN_MESSAGE_PAYLOAD);
    return EFI_BUFFER_TOO_SMALL;
  }

  Dev = DWC3_DEV_FROM_PROTOCOL (This);

  if (!Dev->Started) {
    return EFI_NOT_READY;
  }

  if (Dev->MessageHead == Dev->MessageTail) {
    Ace6XnuDwc3ProcessEvents (Dev);
  }

  if (!Ace6XnuDwc3PopMessage (Dev, &Pending)) {
    *Message     = EfiUsbMsgNone;
    *PayloadSize = 0;
    return EFI_SUCCESS;
  }

  *Message     = Pending.Message;
  *PayloadSize = sizeof (EFI_USBFN_MESSAGE_PAYLOAD);

  CopyMem (Payload, &Pending.Payload, sizeof (EFI_USBFN_MESSAGE_PAYLOAD));

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
Ace6XnuDwc3Transfer (
  IN     EFI_USBFN_IO_PROTOCOL        *This,
  IN     UINT8                         EndpointIndex,
  IN     EFI_USBFN_ENDPOINT_DIRECTION  Direction,
  IN OUT UINTN                        *BufferSize,
  IN OUT VOID                         *Buffer)
{
  DWC3_DEV      *Dev;
  DWC3_ENDPOINT *Endpoint;
  EFI_STATUS     Status;
  UINT8          PhysEpNum;
  UINT32         TrbLength;
  UINT32         TrbType;
  VOID          *DmaBuffer;

  if (This == NULL || BufferSize == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  if (*BufferSize != 0 && Buffer == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Dev = DWC3_DEV_FROM_PROTOCOL (This);

  Status = Ace6XnuDwc3ValidateEndpoint (Dev, EndpointIndex, Direction, &PhysEpNum);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Endpoint = &Dev->Endpoints[PhysEpNum];

  if (!Endpoint->Enabled) {
    DEBUG ((EFI_D_ERROR, "DWC3: Physical EP %u is not configured\n", PhysEpNum));
    return EFI_NOT_READY;
  }

  if (*BufferSize > DWC3_MAX_TRANSFER_SIZE) {
    return EFI_INVALID_PARAMETER;
  }

  if (Endpoint->TransferStarted && PhysEpNum > DWC3_EP0_IN) {
    DEBUG ((EFI_D_ERROR, "DWC3: Physical EP %u already has a transfer in progress\n", PhysEpNum));
    return EFI_NOT_READY;
  }

  TrbLength = (UINT32)*BufferSize;
  DmaBuffer = Buffer;

  Dev->Ep0Bounced = FALSE;

  if (PhysEpNum <= DWC3_EP0_IN) {
    if (Dev->Ep0State != Ace6XnuDwc3Ep0StateData) {
      return EFI_NOT_READY;
    }

    if ((PhysEpNum == DWC3_EP0_IN) != Dev->Ep0ExpectIn) {
      return EFI_INVALID_PARAMETER;
    }

    Ace6XnuDwc3EndTransfer (Dev, PhysEpNum);

    if (TrbLength > Dev->SetupPacket.Length) {
      TrbLength   = Dev->SetupPacket.Length;
      *BufferSize = TrbLength;
    }

    TrbType = DWC3_TRBCTL_CONTROL_DATA;

    if (Direction == EfiUsbEndpointDirectionDeviceRx) {
      if (TrbLength > DWC3_EP0_BOUNCE_SIZE) {
        return EFI_INVALID_PARAMETER;
      }

      Dev->Ep0Bounced      = TRUE;
      Dev->Ep0BounceTarget = Buffer;
      Dev->Ep0BounceLength = TrbLength;

      DmaBuffer = Dev->Ep0Buffer;
      TrbLength = (UINT32)ALIGN_VALUE (TrbLength, Endpoint->MaxPacketSize);

      if (TrbLength > DWC3_EP0_BOUNCE_SIZE) {
        TrbLength = DWC3_EP0_BOUNCE_SIZE;
      }
    }
  } else {
    TrbType = DWC3_TRBCTL_NORMAL;

    if (Direction == EfiUsbEndpointDirectionDeviceRx && Endpoint->MaxPacketSize != 0) {
      TrbLength = (UINT32)ALIGN_VALUE (TrbLength, Endpoint->MaxPacketSize);
    }
  }

  UINT64 DmaPhysical=ace6_usb_dma_physical(&xu_dma_pool,DmaBuffer,TrbLength);
  if(!DmaPhysical)return EFI_INVALID_PARAMETER;
  if (TrbLength != 0 && DmaBuffer == Buffer) {
    if (Direction == EfiUsbEndpointDirectionDeviceTx) {
      WriteBackDataCacheRange (Buffer, TrbLength);
    } else {
      WriteBackInvalidateDataCacheRange (Buffer, TrbLength);
    }
  }

  Endpoint->TransferBuffer    = Buffer;
  Endpoint->TransferTrbLength = TrbLength;

  Status = Ace6XnuDwc3StartTransfer (Dev, PhysEpNum,
                              DmaPhysical,
                              TrbLength, TrbType);
  if (EFI_ERROR (Status)) {
    Endpoint->TransferBuffer = NULL;
    Dev->Ep0Bounced          = FALSE;
    return Status;
  }

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
Ace6XnuDwc3GetMaxTransferSize (
  IN  EFI_USBFN_IO_PROTOCOL *This,
  OUT UINTN                 *MaxTransferSize)
{
  if (This == NULL || MaxTransferSize == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  *MaxTransferSize = DWC3_MAX_TRANSFER_SIZE;

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
Ace6XnuDwc3AllocateTransferBuffer (
  IN  EFI_USBFN_IO_PROTOCOL *This,
  IN  UINTN                  Size,
  OUT VOID                 **Buffer)
{
  DWC3_DEV *Dev;
  UINTN     Pages;
  UINT8     Index;

  if (This == NULL || Buffer == NULL || Size == 0) {
    return EFI_INVALID_PARAMETER;
  }

  Dev = DWC3_DEV_FROM_PROTOCOL (This);

  for (Index = 0; Index < DWC3_MAX_TRANSFER_BUFFERS; Index++) {
    if (Dev->TransferBuffers[Index].Buffer == NULL) {
      break;
    }
  }

  if (Index == DWC3_MAX_TRANSFER_BUFFERS) {
    return EFI_OUT_OF_RESOURCES;
  }

  Pages   = EFI_SIZE_TO_PAGES (Size);
  *Buffer = AllocateAlignedPages (Pages, SIZE_4KB);

  if (*Buffer == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Dev->TransferBuffers[Index].Buffer = *Buffer;
  Dev->TransferBuffers[Index].Pages  = Pages;

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
Ace6XnuDwc3FreeTransferBuffer (
  IN EFI_USBFN_IO_PROTOCOL *This,
  IN VOID                  *Buffer)
{
  DWC3_DEV *Dev;
  UINT8     Index;

  if (This == NULL || Buffer == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Dev = DWC3_DEV_FROM_PROTOCOL (This);

  for (Index = 0; Index < DWC3_MAX_TRANSFER_BUFFERS; Index++) {
    if (Dev->TransferBuffers[Index].Buffer == Buffer) {
      FreeAlignedPages (Buffer, Dev->TransferBuffers[Index].Pages);

      Dev->TransferBuffers[Index].Buffer = NULL;
      Dev->TransferBuffers[Index].Pages  = 0;

      return EFI_SUCCESS;
    }
  }

  return EFI_INVALID_PARAMETER;
}

STATIC
EFI_STATUS
EFIAPI
Ace6XnuDwc3StartController (IN EFI_USBFN_IO_PROTOCOL *This)
{
  DWC3_DEV  *Dev;
  EFI_STATUS Status;

  if (This == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Dev = DWC3_DEV_FROM_PROTOCOL (This);

  if (Dev->Started) {
    return EFI_SUCCESS;
  }

  Status = UsbfnPlatformPhyInit ();
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "DWC3: Failed to initialise the USB PHY! Status = %r\n", Status));
    return Status;
  }

  Status = Ace6XnuDwc3CoreInit (Dev);
  if (EFI_ERROR (Status)) {
    UsbfnPlatformPhyExit ();
    return Status;
  }

  Dev->Started          = TRUE;
  Dev->MessageHead      = 0;
  Dev->MessageTail      = 0;
  Dev->EventTraceBudget = DWC3_EVENT_TRACE_BUDGET;

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
Ace6XnuDwc3StopController (IN EFI_USBFN_IO_PROTOCOL *This)
{
  DWC3_DEV *Dev;
  UINT8     Index;

  if (This == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Dev = DWC3_DEV_FROM_PROTOCOL (This);

  if (!Dev->Started) {
    return EFI_SUCCESS;
  }

  Ace6XnuDwc3RunStop (Dev, FALSE);

  for (Index = 0; Index < Dev->NumPhysicalEps; Index++) {
    Ace6XnuDwc3DisableEndpoint (Dev, Index);
  }

  Ace6XnuDwc3CoreExit (Dev);
  UsbfnPlatformPhyExit ();

  Dev->Started     = FALSE;
  Dev->Speed       = UsbBusSpeedUnknown;
  Dev->MessageHead = 0;
  Dev->MessageTail = 0;

  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
Ace6XnuDwc3SetEndpointPolicy (
  IN EFI_USBFN_IO_PROTOCOL        *This,
  IN UINT8                         EndpointIndex,
  IN EFI_USBFN_ENDPOINT_DIRECTION  Direction,
  IN EFI_USBFN_POLICY_TYPE         PolicyType,
  IN UINTN                         BufferSize,
  IN VOID                         *Buffer)
{
  DWC3_DEV  *Dev;
  EFI_STATUS Status;
  UINT8      PhysEpNum;

  if (This == NULL || Buffer == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Dev = DWC3_DEV_FROM_PROTOCOL (This);

  Status = Ace6XnuDwc3ValidateEndpoint (Dev, EndpointIndex, Direction, &PhysEpNum);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  switch (PolicyType) {
    case EfiUsbPolicyZeroLengthTermination:
      if (BufferSize < sizeof (BOOLEAN)) {
        return EFI_INVALID_PARAMETER;
      }

      Dev->Endpoints[PhysEpNum].ZeroLengthTermination = *(BOOLEAN *)Buffer;
      return EFI_SUCCESS;

    case EfiUsbPolicyMaxTransactionSize:
    case EfiUsbPolicyZeroLengthTerminationSupport:
      return EFI_UNSUPPORTED;

    default:
      return EFI_INVALID_PARAMETER;
  }
}

STATIC
EFI_STATUS
EFIAPI
Ace6XnuDwc3GetEndpointPolicy (
  IN     EFI_USBFN_IO_PROTOCOL        *This,
  IN     UINT8                         EndpointIndex,
  IN     EFI_USBFN_ENDPOINT_DIRECTION  Direction,
  IN     EFI_USBFN_POLICY_TYPE         PolicyType,
  IN OUT UINTN                        *BufferSize,
  IN OUT VOID                         *Buffer)
{
  DWC3_DEV  *Dev;
  EFI_STATUS Status;
  UINT8      PhysEpNum;

  if (This == NULL || BufferSize == NULL || Buffer == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Dev = DWC3_DEV_FROM_PROTOCOL (This);

  Status = Ace6XnuDwc3ValidateEndpoint (Dev, EndpointIndex, Direction, &PhysEpNum);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  switch (PolicyType) {
    case EfiUsbPolicyMaxTransactionSize:
      if (*BufferSize < sizeof (UINTN)) {
        *BufferSize = sizeof (UINTN);
        return EFI_BUFFER_TOO_SMALL;
      }

      *(UINTN *)Buffer = DWC3_MAX_TRANSFER_SIZE;
      *BufferSize      = sizeof (UINTN);
      return EFI_SUCCESS;

    case EfiUsbPolicyZeroLengthTerminationSupport:
      if (*BufferSize < sizeof (BOOLEAN)) {
        *BufferSize = sizeof (BOOLEAN);
        return EFI_BUFFER_TOO_SMALL;
      }

      *(BOOLEAN *)Buffer = TRUE;
      *BufferSize        = sizeof (BOOLEAN);
      return EFI_SUCCESS;

    case EfiUsbPolicyZeroLengthTermination:
      if (*BufferSize < sizeof (BOOLEAN)) {
        *BufferSize = sizeof (BOOLEAN);
        return EFI_BUFFER_TOO_SMALL;
      }

      *(BOOLEAN *)Buffer = Dev->Endpoints[PhysEpNum].ZeroLengthTermination;
      *BufferSize        = sizeof (BOOLEAN);
      return EFI_SUCCESS;

    default:
      return EFI_INVALID_PARAMETER;
  }
}

STATIC
VOID
Ace6XnuDwc3FreeResources (IN DWC3_DEV *Dev)
{
  UINT8 Index;

  if (Dev == NULL) {
    return;
  }

  for (Index = 0; Index < DWC3_MAX_PHYSICAL_EP; Index++) {
    if (Index == DWC3_EP0_IN) {
      continue;
    }

    if (Dev->Endpoints[Index].TrbPool != NULL) {
      Ace6XnuDwc3FreeDmaBuffer (Dev->Endpoints[Index].TrbPool, sizeof (DWC3_TRB) * DWC3_TRB_PER_EP);
    }
  }

  if (Dev->Ep0Buffer != NULL) {
    Ace6XnuDwc3FreeDmaBuffer (Dev->Ep0Buffer, DWC3_EP0_BOUNCE_SIZE);
  }

  if (Dev->EventBuffer != NULL) {
    Ace6XnuDwc3FreeDmaBuffer (Dev->EventBuffer, DWC3_EVENT_BUFFER_SIZE);
  }

  FreePool (Dev);
}

EFI_STATUS
EFIAPI
InitUsbfnAce6XnuDwc3Driver (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_STATUS Status;
  DWC3_DEV  *Dev;
  UINT8      Index;

  Dev = &xu_static_device;ZeroMem(Dev,sizeof(*Dev));
  if (Dev == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Status = UsbfnPlatformGetData (&Dev->Platform);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "DWC3: Unsupported platform! Status = %r\n", Status));
    FreePool (Dev);
    UsbfnPlatformDriverStatus (Status);
    return Status;
  }

  Dev->Signature      = DWC3_DEV_SIGNATURE;
  Dev->Base           = Dev->Platform.ControllerBase;
  Dev->NumPhysicalEps = DWC3_MAX_PHYSICAL_EP;
  Dev->Speed          = UsbBusSpeedUnknown;

  Dev->EventBuffer = Ace6XnuDwc3AllocateDmaBuffer (DWC3_EVENT_BUFFER_SIZE, &Dev->EventBufferPhys);
  if (Dev->EventBuffer == NULL) {
    Status = EFI_OUT_OF_RESOURCES;
    goto Failure;
  }

  Dev->Ep0Buffer = Ace6XnuDwc3AllocateDmaBuffer (DWC3_EP0_BOUNCE_SIZE, &Dev->Ep0BufferPhys);
  if (Dev->Ep0Buffer == NULL) {
    Status = EFI_OUT_OF_RESOURCES;
    goto Failure;
  }

  for (Index = 0; Index < DWC3_MAX_PHYSICAL_EP; Index++) {
    Dev->Endpoints[Index].PhysEpNum = Index;

    if (Index == DWC3_EP0_IN) {
      Dev->Endpoints[Index].TrbPool     = Dev->Endpoints[DWC3_EP0_OUT].TrbPool;
      Dev->Endpoints[Index].TrbPoolPhys = Dev->Endpoints[DWC3_EP0_OUT].TrbPoolPhys;
      continue;
    }

    Dev->Endpoints[Index].TrbPool = Ace6XnuDwc3AllocateDmaBuffer (sizeof (DWC3_TRB) * DWC3_TRB_PER_EP,
                                                           &Dev->Endpoints[Index].TrbPoolPhys);
    if (Dev->Endpoints[Index].TrbPool == NULL) {
      Status = EFI_OUT_OF_RESOURCES;
      goto Failure;
    }
  }

  Dev->UsbfnIo.Revision                 = EFI_USBFN_IO_PROTOCOL_REVISION;
  Dev->UsbfnIo.DetectPort               = Ace6XnuDwc3DetectPort;
  Dev->UsbfnIo.ConfigureEnableEndpoints = Ace6XnuDwc3ConfigureEnableEndpoints;
  Dev->UsbfnIo.GetEndpointMaxPacketSize = Ace6XnuDwc3GetEndpointMaxPacketSize;
  Dev->UsbfnIo.GetDeviceInfo            = Ace6XnuDwc3GetDeviceInfo;
  Dev->UsbfnIo.GetVendorIdProductId     = Ace6XnuDwc3GetVendorIdProductId;
  Dev->UsbfnIo.AbortTransfer            = Ace6XnuDwc3AbortTransfer;
  Dev->UsbfnIo.GetEndpointStallState    = Ace6XnuDwc3GetEndpointStallState;
  Dev->UsbfnIo.SetEndpointStallState    = Ace6XnuDwc3SetEndpointStallState;
  Dev->UsbfnIo.EventHandler             = Ace6XnuDwc3EventHandler;
  Dev->UsbfnIo.Transfer                 = Ace6XnuDwc3Transfer;
  Dev->UsbfnIo.GetMaxTransferSize       = Ace6XnuDwc3GetMaxTransferSize;
  Dev->UsbfnIo.AllocateTransferBuffer   = Ace6XnuDwc3AllocateTransferBuffer;
  Dev->UsbfnIo.FreeTransferBuffer       = Ace6XnuDwc3FreeTransferBuffer;
  Dev->UsbfnIo.StartController          = Ace6XnuDwc3StartController;
  Dev->UsbfnIo.StopController           = Ace6XnuDwc3StopController;
  Dev->UsbfnIo.SetEndpointPolicy        = Ace6XnuDwc3SetEndpointPolicy;
  Dev->UsbfnIo.GetEndpointPolicy        = Ace6XnuDwc3GetEndpointPolicy;

  xu_protocol=&Dev->UsbfnIo;Status=EFI_SUCCESS;


  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "Failed to install USB Function IO Protocol! Status = %r\n", Status));
    goto Failure;
  }

  UsbfnPlatformDriverStatus (EFI_SUCCESS);
  return EFI_SUCCESS;

Failure:
  Ace6XnuDwc3FreeResources (Dev);
  UsbfnPlatformDriverStatus (Status);
  return Status;
}
