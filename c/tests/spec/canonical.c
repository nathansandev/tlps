#include "runner.h"

int tlps_spec_canonical_case(const Tlps_Fixture *fixture)
{
    return fixture != NULL && tlps_spec_compare_canonical_fixture(fixture);
}
