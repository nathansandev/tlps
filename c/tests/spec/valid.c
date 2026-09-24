#include "runner.h"

int tlps_spec_valid_case(const Tlps_Fixture *fixture)
{
    return fixture != NULL &&
           tlps_spec_compare_values_file(fixture->input_path, fixture->values_path);
}
