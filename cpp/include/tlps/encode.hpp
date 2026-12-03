#ifndef TLPS_ENCODE_HPP
#define TLPS_ENCODE_HPP

#include "tlps/document.hpp"

#include <iosfwd>

namespace tlps
{

Result<void, Diagnostic> WriteCanonical(const Document& document, std::ostream& output);

}

#endif
