// +----------------------------------------------------------------+
// | EN  Provides the layouts imported from the reference project.  |
// | UK  Надає компонування форм, імпортовані з еталонного проєкту. |
// +----------------------------------------------------------------+
#include "ReferenceForms.h"
#include <iterator>

namespace {
#include "ReferenceForms.inc"
}

const Form& ReferenceForm(ReferenceWindow window)
{
    static constexpr const Form* forms[]{
        &FormMain, &FormAddTorrent, &FormAddLink, &FormImportTasks,
        &FormPreferences, &FormAbout, &FormUpdater, &FormUninstall
    };
    return *forms[static_cast<int>(window)];
}
