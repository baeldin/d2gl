#pragma once
namespace d2gl::d2 {
struct UnitAny {
	DWORD dwType, dwTxtFileNo, dwUnitId;
};
inline DWORD getUnitID(UnitAny* unit) { return unit->dwUnitId; }
}
