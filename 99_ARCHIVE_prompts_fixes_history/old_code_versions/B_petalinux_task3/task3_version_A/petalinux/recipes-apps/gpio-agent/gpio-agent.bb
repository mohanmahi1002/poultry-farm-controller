# Carries the EXISTING gpio-agent boot script into the new rootfs.
# 1. Copy it from the running board (see build.md step 0) to files/gpio-agent
# 2. Install this recipe dir as project-spec/meta-user/recipes-apps/gpio-agent/
# ASSUMPTION: sysvinit script in /etc/init.d (PetaLinux default init). If the board uses
# systemd or rc.local today, adapt (TODO_USER).
SUMMARY = "gpio-agent boot script (migrated from the existing image)"
LICENSE = "CLOSED"
SRC_URI = "file://gpio-agent"

inherit update-rc.d
INITSCRIPT_NAME = "gpio-agent"
INITSCRIPT_PARAMS = "defaults 90"

do_install() {
    install -d ${D}${sysconfdir}/init.d
    install -m 0755 ${WORKDIR}/gpio-agent ${D}${sysconfdir}/init.d/gpio-agent
}
FILES:${PN} += "${sysconfdir}/init.d/gpio-agent"
