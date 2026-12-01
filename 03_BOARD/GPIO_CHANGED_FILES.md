# GPIO implementation — changed files

Compared with `POULTRY_PROJECT_ORGANIZED_GPIO_UPDATED.zip` supplied for this task. No original files were deleted.

**New files:** 24  
**Modified files:** 49  
**Deleted files:** 0

## Added files

### `03_BOARD/`

- `03_BOARD/boot_services/S98poultry-net`
- `03_BOARD/boot_services/install-gpio-only.sh`
- `03_BOARD/boot_services/net-up-test.sh`
- `03_BOARD/boot_services/net-up.conf.example`
- `03_BOARD/boot_services/net-up.sh`
- `03_BOARD/cloud_agent/clock_policy.h`
- `03_BOARD/cloud_agent/clock_policy_test.c`
- `03_BOARD/cloud_agent/gpio_sync_safety_test.c`
- `03_BOARD/tools/STATIC_CURL_BUILD.md`
- `03_BOARD/tools/build-static-curl-arm.sh`

### `06_LINUX_IMAGE_optional/`

- `06_LINUX_IMAGE_optional/petalinux/services/S98poultry-net`
- `06_LINUX_IMAGE_optional/petalinux/services/net-up.conf.example`
- `06_LINUX_IMAGE_optional/petalinux/services/net-up.sh`

### `07_PC_TESTS_full_tree/`

- `07_PC_TESTS_full_tree/code/3_DEVICE_board/D_cloud_agent/agent/clock_policy.h`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/D_cloud_agent/agent/clock_policy_test.c`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/D_cloud_agent/agent/gpio_sync_safety_test.c`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/D_cloud_agent/tools/STATIC_CURL_BUILD.md`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/D_cloud_agent/tools/build-static-curl-arm.sh`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/petalinux/services/S98poultry-net`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/petalinux/services/install-gpio-only.sh`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/petalinux/services/install-runtime.sh`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/petalinux/services/net-up-test.sh`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/petalinux/services/net-up.conf.example`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/petalinux/services/net-up.sh`

## Modified files

### `02_VITIS/`

- `02_VITIS/daemon/hal/hal_test.c`
- `02_VITIS/daemon/hal/io.c`
- `02_VITIS/daemon/hal/io.h`

### `03_BOARD/`

- `03_BOARD/GPIO_IMPLEMENTATION_REPORT.md`
- `03_BOARD/GPIO_SETUP_WINDOWS.md`
- `03_BOARD/boot_services/install-runtime.sh`
- `03_BOARD/boot_services/poultry-agent.init`
- `03_BOARD/cloud_agent/Makefile`
- `03_BOARD/cloud_agent/S99poultry-agent`
- `03_BOARD/cloud_agent/agent.c`
- `03_BOARD/cloud_agent/agent.conf.example`
- `03_BOARD/cloud_agent/gpio_pins.json.example`
- `03_BOARD/cloud_agent/gpio_sync.c`
- `03_BOARD/cloud_agent/gpio_sync.h`

### `04_GITHUB_UPLOAD/`

- `04_GITHUB_UPLOAD/app.js`
- `04_GITHUB_UPLOAD/index.html`

### `05_GOOGLE_APPS_SCRIPT/`

- `05_GOOGLE_APPS_SCRIPT/code.gs`

### `06_LINUX_IMAGE_optional/`

- `06_LINUX_IMAGE_optional/SETUP_LINUX_IMAGE.md`
- `06_LINUX_IMAGE_optional/petalinux/GPIO_RUNTIME_PREREQUISITES.md`
- `06_LINUX_IMAGE_optional/petalinux/services/poultry-agent.init`
- `06_LINUX_IMAGE_optional/petalinux/tools/install-runtime.sh`

### `07_PC_TESTS_full_tree/`

- `07_PC_TESTS_full_tree/RUN_TESTS.md`
- `07_PC_TESTS_full_tree/code/1_WEBSITE_github_pages/web/app.js`
- `07_PC_TESTS_full_tree/code/1_WEBSITE_github_pages/web/index.html`
- `07_PC_TESTS_full_tree/code/1_WEBSITE_github_pages/web/test/contract_static_test.js`
- `07_PC_TESTS_full_tree/code/2_BACKEND_google_apps_script/code.gs`
- `07_PC_TESTS_full_tree/code/2_BACKEND_google_apps_script/test/gas_harness.js`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/D_cloud_agent/agent/Makefile`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/D_cloud_agent/agent/S99poultry-agent`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/D_cloud_agent/agent/agent.c`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/D_cloud_agent/agent/agent.conf.example`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/D_cloud_agent/agent/agent_it.py`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/D_cloud_agent/agent/agent_real_it.py`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/D_cloud_agent/agent/gpio_e2e_test.js`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/D_cloud_agent/agent/gpio_pins.json.example`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/D_cloud_agent/agent/gpio_sync.c`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/D_cloud_agent/agent/gpio_sync.h`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/D_cloud_agent/agent_it.py`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/D_cloud_agent/agent_real_it.py`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/D_cloud_agent/gpio_e2e_test.js`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/GPIO_IMPLEMENTATION_REPORT.md`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/GPIO_RUNTIME_PREREQUISITES.md`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/GPIO_SETUP_WINDOWS.md`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/daemon/hal/hal_test.c`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/daemon/hal/io.c`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/daemon/hal/io.h`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/petalinux/GPIO_RUNTIME_PREREQUISITES.md`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/petalinux/services/poultry-agent.init`
- `07_PC_TESTS_full_tree/code/3_DEVICE_board/petalinux/tools/install-runtime.sh`

## Unchanged by design

- `01_VIVADO/`: untouched. No XDC, pin constraint, device tree or FPGA design was generated because the carrier-header table is unavailable.
- Legacy `gpio-agent` scripts/config and init service are not in the uploaded archive; no legacy files were edited, stopped or removed.
