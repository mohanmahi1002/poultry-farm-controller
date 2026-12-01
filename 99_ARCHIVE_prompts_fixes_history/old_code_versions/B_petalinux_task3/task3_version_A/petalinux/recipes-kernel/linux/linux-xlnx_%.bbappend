# install as: project-spec/meta-user/recipes-kernel/linux/linux-xlnx_%.bbappend
# and put kernel/user_failsafe.cfg in project-spec/meta-user/recipes-kernel/linux/linux-xlnx/
FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"
SRC_URI:append = " file://user_failsafe.cfg"
