#include "evidence.h"

int evidence_gate(int passages, int groups, int scenarios) {
    return (passages >= 3 && groups >= 2 && scenarios >= 2) ? 1 : 0;
}