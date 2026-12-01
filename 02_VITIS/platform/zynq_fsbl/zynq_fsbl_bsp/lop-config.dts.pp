#line 2 "lop-config.dts"
/dts-v1/;
/ {
        compatible = "system-device-tree-v1,lop";
        lops {
                lop_0 {
                        compatible = "system-device-tree-v1,lop,load";
                        load = "assists/baremetal_validate_comp_xlnx.py";
                };

                lop_1 {
                    compatible = "system-device-tree-v1,lop,assist-v1";
                    node = "/";
                    outdir = "E:/projects/POULTRY_FARM_FINAL_UPDATED_VIVADO_2024_1/POULTRY_PROJECT_ORGANIZED_OLD/02_VITIS/platform/zynq_fsbl/zynq_fsbl_bsp";
                    id = "module,baremetal_validate_comp_xlnx";
                    options = "ps7_cortexa9_0 D:/Vitis/2024.1/data/embeddedsw/lib/sw_services/xilffs_v5_2/src E:/projects/POULTRY_FARM_FINAL_UPDATED_VIVADO_2024_1/POULTRY_PROJECT_ORGANIZED_OLD/02_VITIS/.wsdata/.repo.yaml";
                };

                lop_2 {
                    compatible = "system-device-tree-v1,lop,assist-v1";
                    node = "/";
                    outdir = "E:/projects/POULTRY_FARM_FINAL_UPDATED_VIVADO_2024_1/POULTRY_PROJECT_ORGANIZED_OLD/02_VITIS/platform/zynq_fsbl/zynq_fsbl_bsp";
                    id = "module,baremetal_validate_comp_xlnx";
                    options = "ps7_cortexa9_0 D:/Vitis/2024.1/data/embeddedsw/lib/sw_services/xilrsa_v1_8/src E:/projects/POULTRY_FARM_FINAL_UPDATED_VIVADO_2024_1/POULTRY_PROJECT_ORGANIZED_OLD/02_VITIS/.wsdata/.repo.yaml";
                };

        };
    };
