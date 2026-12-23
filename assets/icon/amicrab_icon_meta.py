"""AmiCrab application icon: DiskObject metadata.

Every non-image field of the shipped AmiCrab.info (0.9.22: the tool icon of
the AmiCrab program; the art is the unchanged OpenClaw icon) is declared here
explicitly. scripts/iconkit.py combines it with the pixels in
amicrab_icon_art.py. No existing icon is used as a template.

The pointer fields of a .info file are only tested for "non-zero" by
icon.library (they say "an image / a ToolTypes array follows"). They hold
fixed marker values so that the build is byte-reproducible.
"""

# struct Gadget (embedded in the DiskObject)
GADGET_ACTIVATION = 0x0001      # GACT_RELVERIFY
GADGET_TYPE = 0x0001            # GTYP_BOOLGADGET
GADGET_USERDATA = 0x00000001    # WB_DISKREVISION 1 (OS 2.x+ icon)

# struct DiskObject
DO_TYPE = 3                     # WBTOOL
DO_STACK = 65536
NO_ICON_POSITION = 0x80000000   # Workbench picks the position

# Non-zero markers for pointer fields (contents are written after the header).
IMAGE_DATA_MARKER = 0x00243A00     # GadgetRender, SelectRender, Image.ImageData
TOOLTYPES_MARKER = 0x002243B8      # do_ToolTypes

# No default tool and no tool window: the icon belongs to the AmiCrab program.
DEFAULT_TOOL = None
TOOL_WINDOW = None

# Generic defaults only. There is deliberately no GATEWAY= or GATEWAY_ID=:
# the Gateway address is entered in Settings on each Amiga. The files are
# named relative to the program drawer (PROGDIR:), wherever the user
# installed AmiCrab; the program resolves them to its drawer at startup.
# Keep this list identical to tools/make_icon_amiga.c (tests check it).
TOOLTYPES = (
    "PORT=18789",
    "SESSION=agent:main:main",
    "IDENTITY=PROGDIR:OpenClaw.identity",
    "CREDENTIALS=PROGDIR:OpenClawChat.credentials",
    "TOKENFILE=PROGDIR:OpenClaw.token",
)

# The icon file next to the program.
ICON_NAME = "AmiCrab"
