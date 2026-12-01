# Hardware pin table (reference only, NOT wired into any build)

`MYC-Y7Z020-V2_Pin_Table_with_FPGA_Pins__1_.xlsx` maps each MYC module edge pin to its FPGA ball.
Nothing in this project reads it. No XDC / Vivado file was generated from it (`01_VIVADO` is unchanged).

What is and is not known:
- Bank 34 pins carry the two PL Ethernet ports and a PL UART. Do NOT use them as GPIO.
- Bank 34 is set to 1.8 V (LVCMOS18) in the community example constraints, written for an older board.
- Bank 35 voltage is UNKNOWN. Measure VDDIO_35_PL (module pad B1) against GND before any use. Never assume 3.3 V.
- The sheet "Header Candidates (B-side)" lists 28 likely header GPIO pins. This is INFERRED FROM PHOTOS, not from the
  schematic. The resistor-to-pin match is by physical position. Verify each pin with a multimeter or the base-board schematic.
- The existing usr_led / usr_gpio lines (EMIO 0 and 1) go to some FPGA pins that are not in this sheet. Find them in
  MYIR's own Vivado project for the V2 board before using any candidate pin.
- The column "Header pin" is still blank and must be filled in by the owner.
