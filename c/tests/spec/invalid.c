#include "runner.h"

int tlps_spec_invalid_case(const Tlps_Fixture *fixture)
{
    return fixture != NULL &&
           tlps_spec_compare_error_file(fixture->input_path, fixture->error_path);
}
