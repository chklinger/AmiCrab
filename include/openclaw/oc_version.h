#ifndef OPENCLAW_OC_VERSION_H
#define OPENCLAW_OC_VERSION_H

/* Product identity: the one place where the current version is maintained.
 * The programs ($VER, window title, About page), the Installer icon
 * (tools/make_installer_icon_amiga.c), the staged package texts
 * (scripts/stage-workbench-package.sh fills in @VERSION@ and @DATE@) and
 * the package and archive names all take it from here. */
#define OC_APP_NAME "AmiCrab"
/* The exact project and window title; it carries no version on purpose. */
#define OC_APP_TITLE "AmiCrab - an OpenClaw Companion for AmigaOS"
/* Proof builds may override the version (-DOC_APP_VERSION=...). */
#ifndef OC_APP_VERSION
#define OC_APP_VERSION "1.0.25"
#endif
#define OC_APP_DATE "29.12.2026"
/* The build of this version: 0 for a release; internal test
 * builds of one version differ only here (-DOC_APP_BUILD=n), so the online
 * update can tell them apart (oc_update_version_compare). */
#ifndef OC_APP_BUILD
#define OC_APP_BUILD 0
#endif
#define OC_APP_NAME_VERSION OC_APP_NAME " " OC_APP_VERSION
#define OC_APP_VERSTAG "$VER: " OC_APP_NAME " " OC_APP_VERSION " (" OC_APP_DATE ")"

/*
 * The chat program is called AmiCrab and Workbench shows its own tool icon
 * AmiCrab.info. The install drawer is chosen by the user (the installers
 * propose OC_INSTALL_DEFAULT_DRAWER); every program finds its files through
 * PROGDIR:, so nothing below names a fixed drawer. The background node keeps
 * its OpenClaw names (OpenClawNode, OpenClawStart, "OpenClaw Node").
 */
#define OC_APP_ICON "PROGDIR:AmiCrab"
#define OC_INSTALL_DEFAULT_DRAWER "SYS:Tools/AmiCrab"

#endif
