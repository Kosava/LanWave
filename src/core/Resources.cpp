#include "Resources.h"

#include <QtGlobal>
#include <QResource>

static void initLanwaveResources() { Q_INIT_RESOURCE(lanwave); }

namespace bc {
void ensureResources() {
    static const bool once = (initLanwaveResources(), true);
    (void)once;
}
}
