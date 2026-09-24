#include "runner.h"

int tlps_spec_limits_case(const Tlps_Fixture *fixture)
{
    return fixture != NULL &&
           tlps_spec_compare_limits_fixture(fixture);
}
