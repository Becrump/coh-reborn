"""Atlas Park core streets, drawn by hand over the original zone's overhead render
(CoHReborn/out/atlas_reborn/guide/color_top.png), regularized to straight runs. UE metres, guides frame.
(name, kind, points). Avenues 24 m, streets 16 m."""
CORE_STREETS = [
    # plaza block (City Hall north, statue south, lawns either side)
    ("Plaza_West_Ave", "Avenue", [(217, -93), (217, 380)]),
    ("Plaza_East_Ave", "Avenue", [(-140, -93), (-140, 380)]),
    ("Plaza_North_St", "Avenue", [(497, 380), (-140, 380)]),
    ("Plaza_South_St", "Street", [(217, 20), (-140, 20)]),
    ("Paragon_Ave_S", "Avenue", [(40, 20), (40, -173)]),
    # west side: lake park and the blocks around it
    ("Lake_East_St", "Street", [(369, 640), (369, -93)]),
    ("West_Ave", "Avenue", [(497, 640), (497, -173)]),
    ("Lake_South_St", "Street", [(497, 147), (217, 147)]),
    ("West_Outer_Ave", "Avenue", [(613, 640), (613, -173)]),
    ("West_Edge_St", "Street", [(820, 600), (820, -173)]),
    ("West_Top_St", "Street", [(820, 600), (613, 600)]),
    # north (map top) band
    ("North_Ave", "Avenue", [(613, 640), (-140, 640)]),
    ("North_Mid_St", "Street", [(497, 513), (-453, 513)]),
    ("North_Link_St", "Street", [(27, 640), (27, 513)]),
    # east side (map right)
    ("East_Ave", "Avenue", [(-140, 640), (-140, 380)]),
    ("East_Mid_St", "Street", [(-260, 690), (-260, -93)]),
    ("East_Inner_St", "Street", [(-367, 513), (-367, 150)]),
    ("East_Outer_Ave", "Avenue", [(-453, 690), (-453, -173)]),
    ("East_Top_St", "Street", [(-260, 690), (-453, 690)]),
    ("East_400_St", "Street", [(-140, 400), (-453, 400)]),
    ("East_150_St", "Street", [(-140, 150), (-453, 150)]),
    # south (map bottom) band
    ("South_Ave", "Avenue", [(613, -93), (-453, -93)]),
    ("South_Edge_Ave", "Avenue", [(820, -173), (-453, -173)]),
    ("South_Mid_St", "Street", [(300, -93), (300, -173)]),
    ("South_Mid2_St", "Street", [(-260, -93), (-260, -173)]),
]
