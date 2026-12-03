#ifndef TLPS_CPP_INTERNAL_NATIVE_DOCUMENT_FACTORY_HPP
#define TLPS_CPP_INTERNAL_NATIVE_DOCUMENT_FACTORY_HPP

#include "internal/storage.hpp"

namespace tlps::detail
{

class NativeDocumentFactory
{
public:
    static Document MakeDocument(std::shared_ptr<const Storage> storage)
    {
        return Document(std::move(storage));
    }

    static Result<std::string, Diagnostic> CanonicalDocument(const ValueView& value)
    {
        if (!value.m_storage)
            return Result<std::string, Diagnostic>::Success({});
        return Document(value.m_storage).Canonical();
    }
};

} // namespace tlps::detail

#endif
