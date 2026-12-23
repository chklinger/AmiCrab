#include <exec/types.h>
#include <libraries/locale.h>
#include <utility/tagitem.h>
#include <proto/exec.h>
#include <proto/locale.h>

#include "openclaw/oc_text.h"
#include "openclaw/oc_text_amiga.h"

struct LocaleBase *LocaleBase = NULL;
static struct Catalog *catalog = NULL;

/* GetCatalogStr() with a NULL default: NULL means the catalog lacks the id. */
static const char *catalog_lookup(void *context, unsigned long id)
{
    (void)context;
    return (const char *)GetCatalogStr(catalog, (LONG)id, NULL);
}

unsigned long oc_text_amiga_open(void)
{
    oc_text_amiga_close();
    LocaleBase = (struct LocaleBase *)OpenLibrary((CONST_STRPTR)"locale.library", 38UL);
    if (LocaleBase == NULL) return 0UL;
    catalog = OpenCatalog(NULL, (STRPTR)OC_CATALOG_NAME,
        OC_BuiltInLanguage, (ULONG)"english",
        OC_Version, (ULONG)OC_CATALOG_VERSION,
        TAG_DONE);
    if (catalog == NULL) return 0UL;
    return oc_text_install(catalog_lookup, NULL);
}

const char *oc_text_amiga_language(void)
{
    if (catalog == NULL || catalog->cat_Language == NULL) return NULL;
    return (const char *)catalog->cat_Language;
}

int oc_text_amiga_has_locale(void)
{
    return LocaleBase != NULL;
}

void oc_text_amiga_close(void)
{
    oc_text_reset();
    if (LocaleBase != NULL) {
        if (catalog != NULL) CloseCatalog(catalog);
        CloseLibrary((struct Library *)LocaleBase);
    }
    catalog = NULL;
    LocaleBase = NULL;
}
