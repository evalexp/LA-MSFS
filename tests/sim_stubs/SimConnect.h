// Native test stub of the small SimConnect surface used by module.cpp.
// Struct field order mirrors SimConnect.h so module code sees the same offsets.
#pragma once

#include <cstdint>

#include "MSFS/MSFS_WindowsTypes.h"

using HRESULT = long;
#ifndef S_OK
#define S_OK 0L
#endif
#ifndef E_FAIL
#define E_FAIL static_cast<HRESULT>(0x80004005L)
#endif
#define FAILED(hr) ((hr) < 0)
#ifndef CALLBACK
#define CALLBACK
#endif

constexpr DWORD SIMCONNECT_OBJECT_ID_USER = 0;

enum SIMCONNECT_DATATYPE : DWORD {
  SIMCONNECT_DATATYPE_FLOAT64 = 4,
  SIMCONNECT_DATATYPE_STRING32 = 6,
  SIMCONNECT_DATATYPE_STRING256 = 7,
};

constexpr DWORD SIMCONNECT_PERIOD_NEVER = 0;
constexpr DWORD SIMCONNECT_PERIOD_SIM_FRAME = 3;
constexpr DWORD SIMCONNECT_PERIOD_SECOND = 2;

constexpr DWORD SIMCONNECT_DATA_REQUEST_FLAG_CHANGED = 0x00000002;

constexpr DWORD SIMCONNECT_FACILITY_LIST_TYPE_AIRPORT = 0;

constexpr DWORD SIMCONNECT_RECV_ID_EXCEPTION = 1;
constexpr DWORD SIMCONNECT_RECV_ID_EVENT = 4;
constexpr DWORD SIMCONNECT_RECV_ID_EVENT_FILENAME = 6;
constexpr DWORD SIMCONNECT_RECV_ID_SIMOBJECT_DATA = 8;
constexpr DWORD SIMCONNECT_RECV_ID_AIRPORT_LIST = 18;
constexpr DWORD SIMCONNECT_RECV_ID_EVENT_EX1 = 29;
constexpr DWORD SIMCONNECT_RECV_ID_FACILITY_DATA = 30;
constexpr DWORD SIMCONNECT_RECV_ID_FACILITY_DATA_END = 31;

constexpr DWORD SIMCONNECT_FACILITY_DATA_AIRPORT = 0;
constexpr DWORD SIMCONNECT_FACILITY_DATA_RUNWAY = 1;
constexpr DWORD SIMCONNECT_FACILITY_DATA_PAVEMENT = 15;

struct SIMCONNECT_RECV {
  DWORD dwSize;
  DWORD dwVersion;
  DWORD dwID;
};

struct SIMCONNECT_RECV_EXCEPTION : SIMCONNECT_RECV {
  DWORD dwException;
  DWORD dwSendID;
};

struct SIMCONNECT_RECV_EVENT : SIMCONNECT_RECV {
  DWORD uGroupID;
  DWORD uEventID;
  DWORD dwData;
};

struct SIMCONNECT_RECV_SIMOBJECT_DATA : SIMCONNECT_RECV {
  DWORD dwRequestID;
  DWORD dwObjectID;
  DWORD dwDefineID;
  DWORD dwFlags;
  DWORD dwentrynumber;
  DWORD dwoutof;
  DWORD dwDefineCount;
  DWORD dwData;
};

struct SIMCONNECT_DATA_FACILITY_AIRPORT {
  char Ident[9];
  char Region[3];
  double Latitude;
  double Longitude;
  double Altitude;
};

struct SIMCONNECT_RECV_FACILITIES_LIST : SIMCONNECT_RECV {
  DWORD dwRequestID;
  DWORD dwArraySize;
  DWORD dwEntryNumber;
  DWORD dwOutOf;
};

struct SIMCONNECT_RECV_AIRPORT_LIST : SIMCONNECT_RECV_FACILITIES_LIST {
  SIMCONNECT_DATA_FACILITY_AIRPORT rgData[1];
};

struct SIMCONNECT_RECV_FACILITY_DATA : SIMCONNECT_RECV {
  DWORD UserRequestId;
  DWORD UniqueRequestId;
  DWORD ParentUniqueRequestId;
  DWORD Type;
  DWORD IsListItem;
  DWORD ItemIndex;
  DWORD ListSize;
  DWORD Data;
};

struct SIMCONNECT_RECV_FACILITY_DATA_END : SIMCONNECT_RECV {
  DWORD RequestId;
};

using DispatchProc = void (*)(SIMCONNECT_RECV* pData, DWORD cbData, void* pContext);

extern "C" {
HRESULT SimConnect_Open(HANDLE* phSimConnect, const char* szName, void* hWnd, DWORD UserEventWinProc,
                        HANDLE hEventHandle, DWORD ConfigIndex);
HRESULT SimConnect_Close(HANDLE hSimConnect);
HRESULT SimConnect_AddToDataDefinition(HANDLE hSimConnect, DWORD DefineID, const char* DatumName,
                                       const char* UnitsName, DWORD DatumType);
HRESULT SimConnect_AddToFacilityDefinition(HANDLE hSimConnect, DWORD DefineID, const char* FieldName);
HRESULT SimConnect_RequestDataOnSimObject(HANDLE hSimConnect, DWORD RequestID, DWORD DefineID,
                                          DWORD ObjectID, DWORD Period, DWORD Flags = 0);
HRESULT SimConnect_SubscribeToSystemEvent(HANDLE hSimConnect, DWORD EventID, const char* SystemEventName);
HRESULT SimConnect_CallDispatch(HANDLE hSimConnect, DispatchProc pfcnDispatch, void* pContext);
HRESULT SimConnect_RequestFacilitiesList_EX1(HANDLE hSimConnect, DWORD type, DWORD RequestID);
HRESULT SimConnect_RequestFacilityData(HANDLE hSimConnect, DWORD DefineID, DWORD RequestID,
                                       const char* ICAO, const char* Region);
}
