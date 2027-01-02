#include "document_session_impl.hpp"

#include <TDataStd_Integer.hxx>

namespace spark3d::document {

void DocumentSession::Impl::CountInOcaf() {
    // OCAF counts the undo steps, and the snapshots beside them keep the document. It records no step for a command
    // that leaves its labels alone, so each one raises this number. The model itself is not in there.
    TDataStd_Integer::Set(doc->Main(), ++ocafRevision);
}

int DocumentSession::OcafUndoCount() const {
    return impl_->doc->GetAvailableUndos();
}

int DocumentSession::OcafRedoCount() const {
    return impl_->doc->GetAvailableRedos();
}

} // namespace spark3d::document
