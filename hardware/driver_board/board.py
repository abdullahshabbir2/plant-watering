"""Plant watering driver board, rev A: the single source for schematic, PCB and BOM.

Regenerate everything with hardware/build.sh. Coordinates: schematic in mm on an A3
sheet; PCB in mm from the top left board corner, y down, rotation in degrees.
"""
from model import Board, Part

BOARD = Board(
    name="driver_board",
    title="Plant watering driver board",
    rev="A",
    company="Abdullah Shabbir",
    width=90.0,
    height=65.0,
    layers=2,
    mounting_holes=[(4.5, 4.5), (85.5, 4.0), (4.5, 60.5), (85.5, 60.5)],
    power_nets=("GND", "+3V3", "+5V", "VBUS"),
    netclasses={
        # 0.6 mm on 1 oz outer copper carries about 1.8 A at a 10 C rise (IPC-2221).
        "Power": {"track": 0.6, "clearance": 0.2, "via": 0.8, "drill": 0.4,
                  "nets": ["+5V", "PUMP_N", "VALVE1_N", "VALVE2_N", "VALVE3_N"]},
        # VBUS leaves 0.3 mm wide USB-C pads at 0.5 mm pitch; four parallel pads share the current.
        "VBus": {"track": 0.3, "clearance": 0.2, "via": 0.8, "drill": 0.4, "nets": ["VBUS"]},
        "Supply3V3": {"track": 0.4, "clearance": 0.2, "via": 0.8, "drill": 0.4,
                      "nets": ["+3V3", "VSENS"]},
    },
    notes=[
        (20, 18, "POWER: USB-C 5 V in, 1.5 A polyfuse, ESD, 3.3 V LDO for the ESP32"),
        (20, 108, "USB-UART (CH340C at 3.3 V) with DTR/RTS auto reset and boot"),
        (165, 18, "ESP32-WROOM-32E. ADC1 only (ADC2 unusable with Wi-Fi)"),
        (270, 18, "SOIL PROBES: powered through the P-FET load switch only while read; RC filter into ADC1"),
        (270, 170, "PUMP + 3 VALVES: AO3400A low side switches, SS14 flyback, 100k gate pull downs keep loads off in reset"),
        (20, 200, "UI, programming header, test points"),
    ],
)

R0603 = "Resistor_SMD:R_0603_1608Metric"
C0603 = "Capacitor_SMD:C_0603_1608Metric"
C0805 = "Capacitor_SMD:C_0805_2012Metric"
SOT23 = "Package_TO_SOT_SMD:SOT-23"
TERM = "TerminalBlock_Phoenix:TerminalBlock_Phoenix_MKDS-1,5-2-5.08_1x02_P5.08mm_Horizontal"

YAGEO = {"10k": "RC0603FR-0710KL", "100k": "RC0603FR-07100KL", "1k": "RC0603FR-071KL",
         "5.1k": "RC0603FR-075K1L", "100R": "RC0603FR-07100RL", "470R": "RC0603FR-07470RL"}
SAMSUNG = {"100nF": ("CL10B104KB8NNNC", C0603), "1uF": ("CL10A105KB8NNNC", C0603),
           "10uF": ("CL21A106KAYNNNE", C0805), "22uF": ("CL21A226MAQNNNE", C0805)}


def R(ref, value, a, b, sch, pcb):
    return Part(ref, "Device:R_Small", value, R0603, {"1": a, "2": b}, sch, pcb,
                {"Manufacturer": "Yageo", "MPN": YAGEO[value]})


def C(ref, value, a, b, sch, pcb):
    mpn, fp = SAMSUNG[value]
    return Part(ref, "Device:C_Small", value, fp, {"1": a, "2": b}, sch, pcb,
                {"Manufacturer": "Samsung", "MPN": mpn})


def NFET(ref, g, s, d, sch, pcb):
    return Part(ref, "Transistor_FET:AO3400A", "AO3400A", SOT23, {"1": g, "2": s, "3": d}, sch,
                pcb, {"Manufacturer": "Alpha & Omega", "MPN": "AO3400A"})


def SS14(ref, k, a, sch, pcb):
    return Part(ref, "Diode:SS14", "SS14", "Diode_SMD:D_SMA", {"1": k, "2": a}, sch, pcb,
                {"Manufacturer": "onsemi", "MPN": "SS14"})


def TERMINAL(ref, a, b, sch, pcb, label):
    return Part(ref, "Connector_Generic:Conn_01x02", label, TERM, {"1": a, "2": b}, sch, pcb,
                {"Manufacturer": "Phoenix Contact", "MPN": "1729128"})


ESP_PINS = {
    "1": "GND", "15": "GND", "38": "GND", "39": "GND", "2": "+3V3", "3": "EN",
    "4": "ADC1", "5": "ADC2", "6": "ADC3", "7": "FLOAT_IN",
    "8": "VALVE3_EN", "10": "PUMP_EN", "11": "VALVE1_EN", "12": "VALVE2_EN",
    "25": "IO0", "26": "LED", "34": "ESP_RXD0", "35": "ESP_TXD0", "37": "SENS_EN",
}

PARTS = [
    # ---------------- power ----------------
    Part("J1", "Connector:USB_C_Receptacle_USB2.0_16P", "USB-C",
         "Connector_USB:USB_C_Receptacle_GCT_USB4105-xx-A_16P_TopMnt_Horizontal",
         {"A1": "GND", "A12": "GND", "B1": "GND", "B12": "GND", "S1": "GND",
          "A4": "VBUS", "A9": "VBUS", "B4": "VBUS", "B9": "VBUS",
          "A5": "CC1", "B5": "CC2", "A6": "USB_DP", "B6": "USB_DP", "A7": "USB_DN", "B7": "USB_DN"},
         (40, 60), (4.3, 30.0, 270), {"Manufacturer": "GCT", "MPN": "USB4105-GF-A"}),
    R("R1", "5.1k", "CC1", "GND", (75, 45), (11.0, 24.0, 90)),
    R("R2", "5.1k", "CC2", "GND", (85, 45), (11.0, 36.0, 90)),
    Part("U4", "Power_Protection:USBLC6-2SC6", "USBLC6-2SC6", "Package_TO_SOT_SMD:SOT-23-6",
         {"1": "USB_DP", "6": "USB_DP", "3": "USB_DN", "4": "USB_DN", "2": "GND", "5": "VBUS"},
         (75, 80), (12.0, 30.0, 90), {"Manufacturer": "STMicroelectronics", "MPN": "USBLC6-2SC6"}),
    Part("F1", "Device:Polyfuse_Small", "1.5A hold", "Fuse:Fuse_1206_3216Metric",
         {"1": "VBUS", "2": "+5V"}, (100, 45), (12.0, 43.0, 90),
         {"Manufacturer": "Littelfuse", "MPN": "1206L150THYR"}),
    Part("C1", "Device:C_Polarized_Small", "470uF 10V", "Capacitor_SMD:CP_Elec_8x10",
         {"1": "+5V", "2": "GND"}, (115, 45), (13.0, 54.0, 0),
         {"Manufacturer": "Panasonic", "MPN": "EEE-FK1A471P"}),
    C("C2", "10uF", "+5V", "GND", (125, 45), (18.0, 47.0, 90)),
    Part("U2", "Regulator_Linear:AMS1117-3.3", "AMS1117-3.3",
         "Package_TO_SOT_SMD:SOT-223-3_TabPin2", {"1": "GND", "2": "+3V3", "3": "+5V"},
         (140, 50), (24.0, 41.0, 0), {"Manufacturer": "Advanced Monolithic Systems",
                                       "MPN": "AMS1117-3.3"}),
    C("C3", "10uF", "+5V", "GND", (125, 70), (18.0, 41.5, 90)),
    C("C4", "22uF", "+3V3", "GND", (150, 70), (30.0, 41.5, 90)),
    C("C5", "100nF", "+3V3", "GND", (158, 70), (30.0, 46.0, 90)),

    # ---------------- USB-UART + auto reset ----------------
    Part("U3", "Interface_USB:CH340C", "CH340C", "Package_SO:SOIC-16_3.9x9.9mm_P1.27mm",
         {"1": "GND", "2": "CH_TXD", "3": "ESP_TXD0", "4": "CH_V3", "5": "USB_DP", "6": "USB_DN",
          "13": "DTR", "14": "RTS", "15": "GND", "16": "+3V3"},
         (60, 145), (21.0, 21.0, 0), {"Manufacturer": "WCH", "MPN": "CH340C"}),
    C("C14", "100nF", "+3V3", "GND", (40, 130), (26.5, 14.5, 90)),
    # CH340C runs from 3.3 V: datasheet ties V3 to VCC. The 0R link keeps its internal
    # regulator output (V3) a separate net so it can be cut for 5 V operation.
    Part("R24", "Device:R_Small", "0R", R0603, {"1": "CH_V3", "2": "+3V3"}, (40, 160),
         (14.0, 18.0, 90), {"Manufacturer": "Yageo", "MPN": "RC0603JR-070RL"}),
    R("R21", "470R", "CH_TXD", "ESP_RXD0", (95, 125), (27.0, 19.0, 0)),
    Part("Q1", "Transistor_BJT:MMBT3904", "MMBT3904", SOT23,
         {"1": "Q1_B", "2": "RTS", "3": "EN"}, (120, 150), (30.0, 27.0, 0),
         {"Manufacturer": "onsemi", "MPN": "MMBT3904LT1G"}),
    Part("Q2", "Transistor_BJT:MMBT3904", "MMBT3904", SOT23,
         {"1": "Q2_B", "2": "DTR", "3": "IO0"}, (120, 175), (30.0, 32.5, 0),
         {"Manufacturer": "onsemi", "MPN": "MMBT3904LT1G"}),
    R("R22", "10k", "DTR", "Q1_B", (100, 150), (25.0, 28.0, 90)),
    R("R23", "10k", "RTS", "Q2_B", (100, 175), (25.0, 32.0, 90)),

    # ---------------- ESP32 ----------------
    Part("U1", "RF_Module:ESP32-WROOM-32E", "ESP32-WROOM-32E-N4", "RF_Module:ESP32-WROOM-32E",
         ESP_PINS, (200, 95), (45.0, 13.0, 0),
         {"Manufacturer": "Espressif", "MPN": "ESP32-WROOM-32E-N4"}),
    C("C7", "10uF", "+3V3", "GND", (170, 150), (33.0, 9.0, 90)),
    C("C8", "100nF", "+3V3", "GND", (178, 150), (33.0, 13.0, 90)),
    R("R3", "10k", "+3V3", "EN", (190, 150), (32.0, 17.5, 0)),
    C("C6", "1uF", "EN", "GND", (198, 150), (32.0, 21.5, 0)),
    R("R4", "10k", "+3V3", "IO0", (215, 150), (58.5, 27.0, 90)),

    # ---------------- soil probes ----------------
    Part("Q3", "Transistor_FET:AO3401A", "AO3401A", SOT23,
         {"1": "SENS_EN", "2": "+3V3", "3": "VSENS"}, (300, 50), (66.0, 30.0, 0),
         {"Manufacturer": "Alpha & Omega", "MPN": "AO3401A"}),
    R("R5", "100k", "+3V3", "SENS_EN", (285, 50), (62.0, 30.0, 90)),
    C("C9", "1uF", "VSENS", "GND", (320, 50), (70.0, 30.0, 90)),
] + [
    p for i in range(3) for p in (
        Part(f"J{2 + i}", "Connector_Generic:Conn_01x03", f"Soil probe {i + 1}",
             "Connector_JST:JST_PH_B3B-PH-K_1x03_P2.00mm_Vertical",
             {"1": "VSENS", "2": "GND", "3": f"PROBE{i + 1}"}, (390, 45 + 30 * i),
             (85.0, 14.5 + 9.5 * i, 90), {"Manufacturer": "JST", "MPN": "B3B-PH-K-S"}),
        R(f"R{6 + i}", "1k", f"PROBE{i + 1}", f"ADC{i + 1}", (345, 45 + 30 * i),
          (78.0, 13.5 + 9.5 * i, 0)),
        C(f"C{10 + i}", "100nF", f"ADC{i + 1}", "GND", (360, 50 + 30 * i),
          (78.0, 16.5 + 9.5 * i, 0)),
    )
] + [
    # ---------------- float switch ----------------
    Part("J5", "Connector_Generic:Conn_01x02", "Float switch",
         "Connector_JST:JST_PH_B2B-PH-K_1x02_P2.00mm_Vertical",
         {"1": "FLOAT", "2": "GND"}, (390, 145), (85.0, 42.5, 90),
         {"Manufacturer": "JST", "MPN": "B2B-PH-K-S"}),
    R("R10", "1k", "FLOAT", "FLOAT_IN", (360, 140), (79.0, 40.0, 0)),
    R("R9", "10k", "+3V3", "FLOAT_IN", (345, 140), (75.0, 40.0, 0)),
    C("C13", "100nF", "FLOAT_IN", "GND", (345, 160), (79.0, 43.0, 0)),

    # ---------------- pump and valves ----------------
] + [
    p for i, (en, drv, label) in enumerate([("PUMP_EN", "PUMP_N", "Pump 5V"),
                                            ("VALVE1_EN", "VALVE1_N", "Valve 1"),
                                            ("VALVE2_EN", "VALVE2_N", "Valve 2"),
                                            ("VALVE3_EN", "VALVE3_N", "Valve 3")])
    for p in (
        NFET(f"Q{4 + i}", f"G{i}", "GND", drv, (300 + 25 * i, 210), (36.0 + 12.5 * i, 47.5, 0)),
        R(f"R{11 + 2 * i}", "100R", en, f"G{i}", (285 + 25 * i, 195), (31.5 + 12.5 * i, 45.0, 90)),
        R(f"R{12 + 2 * i}", "100k", f"G{i}", "GND", (285 + 25 * i, 225), (31.5 + 12.5 * i, 49.5, 90)),
        SS14(f"D{1 + i}", "+5V", drv, (305 + 25 * i, 185), (36.0 + 12.5 * i, 43.0, 180)),
        TERMINAL(f"J{6 + i}", "+5V", drv, (305 + 25 * i, 250), (33.0 + 12.5 * i, 58.5, 0), label),
    )
] + [
    # ---------------- UI, header, test points ----------------
    R("R19", "1k", "LED", "LED_A", (40, 230), (39.0, 31.0, 0)),
    Part("D5", "Device:LED_Small", "Green", "LED_SMD:LED_0603_1608Metric",
         {"1": "GND", "2": "LED_A"}, (55, 230), (42.5, 31.0, 180),
         {"Manufacturer": "Lite-On", "MPN": "LTST-C191KGKT"}),
    R("R20", "1k", "+3V3", "PWR_A", (40, 255), (39.0, 34.0, 0)),
    Part("D6", "Device:LED_Small", "Red", "LED_SMD:LED_0603_1608Metric",
         {"1": "GND", "2": "PWR_A"}, (55, 255), (42.5, 34.0, 180),
         {"Manufacturer": "Lite-On", "MPN": "LTST-C191KRKT"}),
    Part("SW1", "Switch:SW_Push", "RESET", "Button_Switch_SMD:SW_SPST_TL3342",
         {"1": "EN", "2": "GND"}, (80, 230), (9.0, 13.0, 0),
         {"Manufacturer": "E-Switch", "MPN": "TL3342F160QG"}),
    Part("SW2", "Switch:SW_Push", "BOOT", "Button_Switch_SMD:SW_SPST_TL3342",
         {"1": "IO0", "2": "GND"}, (80, 255), (25.5, 60.0, 0),
         {"Manufacturer": "E-Switch", "MPN": "TL3342F160QG"}),
    Part("J10", "Connector_Generic:Conn_01x04", "UART", 
         "Connector_PinHeader_2.54mm:PinHeader_1x04_P2.54mm_Vertical",
         {"1": "GND", "2": "ESP_TXD0", "3": "ESP_RXD0", "4": "+3V3"}, (110, 240),
         (48.0, 37.0, 90), {"Manufacturer": "Amphenol", "MPN": "10129378-904001BLF"}),
    Part("TP1", "Connector:TestPoint", "+5V", "TestPoint:TestPoint_Pad_D1.5mm", {"1": "+5V"},
         (140, 230), (21.0, 50.0, 0)),
    Part("TP2", "Connector:TestPoint", "+3V3", "TestPoint:TestPoint_Pad_D1.5mm", {"1": "+3V3"},
         (150, 230), (35.0, 31.0, 0)),
    Part("TP3", "Connector:TestPoint", "GND", "TestPoint:TestPoint_Pad_D1.5mm", {"1": "GND"},
         (160, 230), (35.0, 34.5, 0)),
    Part("TP4", "Connector:TestPoint", "VSENS", "TestPoint:TestPoint_Pad_D1.5mm", {"1": "VSENS"},
         (170, 230), (66.0, 34.0, 0)),
]

for tp in PARTS:
    if tp.ref.startswith("TP"):
        tp.in_bom = False
