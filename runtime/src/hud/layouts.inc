// SPDX-License-Identifier: MPL-2.0
// Where the rooms of a level stand on its map, in the measure of the game: our own arrangement after its numbers. level_map.h says what the columns are.
constexpr MapRoom kMapRooms[] = {
    {305, 0, 0, 1650, 260, {-900, 750}, {-30, 230}},  // an1_01: start of the level
    {306, 1790, 0, 2530, 480, {-1280, 1250}, {-30, 450}},  // an1_02: next on the way
    {307, 4460, -2000, 2500, 2140, {-1250, 1250}, {-30, 2110}},  // an1_03: the river: its shores are at the height of 2
    {308, 7100, 0, 2018, 260, {-1018, 1000}, {-30, 230}},  // an1_04: the other shore
    {309, 9258, 100, 700, 260, {-350, 350}, {-30, 230}},  // an1_05: next on the way
    {312, 4460, 275, 1012, 260, {-512, 500}, {-30, 230}},  // an1_08: the upper door at the right end: true height
    {310, 5610, -2570, 2650, 480, {-1650, 1000}, {-30, 450}},  // an1_06: the locked door at the bottom of the river: below it
    {311, 8510, -2770, 1615, 340, {-815, 800}, {-30, 310}},  // an1_07: next on the way
    {313, 7460, -2920, 500, 260, {-300, 200}, {-30, 230}},  // an1_09: straight under the pipe
    {314, 1770, -525, 500, 315, {-300, 200}, {-30, 285}},  // an1_10: straight under the pipe
    {315, 3559, -350, 500, 260, {-300, 200}, {-30, 230}},  // an1_11: straight under the pipe
    {316, 0, 0, 751, 260, {-350, 401}, {-30, 230}},  // an2_01: start of the level
    {317, 891, 0, 600, 1590, {-300, 300}, {-30, 1560}},  // an2_02: next on the way
    {318, 1631, 1450, 751, 260, {-350, 401}, {-30, 230}},  // an2_03: door high on the right: true height
    {319, 2522, 1450, 1000, 260, {-500, 500}, {-30, 230}},  // an2_04: right door
    {320, 3772, 0, 350, 2220, {-350, 350}, {-30, 4410}},  // an2_05: the high tower. On the ground beside the others, or the page were twice as high
    {325, 4262, 1625, 1500, 260, {-300, 1200}, {-30, 230}},  // an2_10: the pipe at the right goes down: a little lower
    {322, 4432, 2146, 625, 260, {-325, 300}, {-30, 230}},  // an2_07: left door of 7, same floor
    {321, 5197, 2135, 751, 260, {-350, 401}, {-30, 230}},  // an2_06: door at the top of the tower: true height
    {323, 6198, 2035, 4100, 1240, {-450, 3650}, {-130, 1110}},  // an2_08: the locked door in the middle
    {324, 4388, 2946, 1500, 260, {-750, 750}, {-30, 230}},  // an2_09: door at the top right; the free corner is above, at the left
    {326, 0, 0, 1770, 3365, {-870, 900}, {-30, 3335}},  // an3_01: start of the level. All stairs stand side by side on one ground: over each other they would be six pages high
    {337, 2020, 0, 897, 2232, {-894, 900}, {-30, 4435}},  // an3_12: stair 2
    {338, 3167, 0, 1770, 2515, {-900, 870}, {-30, 2485}},  // an3_13: stair 3
    {330, 5077, 850, 739, 260, {-369, 370}, {-30, 230}},  // an3_05: door at the right: true height
    {331, 5337, 1200, 939, 260, {-394, 545}, {-30, 230}},  // an3_06: left door of stair 4: beside it
    {327, 6526, 0, 1870, 2190, {-1000, 870}, {-30, 2160}},  // an3_02: stair 4
    {332, 5337, 2000, 740, 260, {-370, 370}, {-30, 230}},  // an3_07: left door high on stair 4: true height
    {328, 8646, 0, 1175, 2000, {-920, 1430}, {-130, 3870}},  // an3_03: stair 5
    {333, 6656, 2680, 1890, 260, {-970, 920}, {-30, 230}},  // an3_08: right door of stair 4: above, where the stair leaves space
    {334, 8796, 2340, 740, 260, {-370, 370}, {-30, 230}},  // an3_09: left door of stair 5: above, where the half stair leaves space
    {339, 10071, 0, 1840, 2740, {-920, 920}, {-30, 2710}},  // an3_14: stair 6
    {336, 10071, 3030, 527, 260, {-259, 268}, {-30, 230}},  // an3_11: right door of stair 5: beside it, above 6
    {335, 10848, 3030, 740, 260, {-370, 370}, {-30, 230}},  // an3_10: right door of stair 5: beside it, above 6
    {340, 12161, 0, 920, 3546, {-920, 920}, {-30, 7062}},  // an3_15: stair 7
    {329, 10815, 3636, 2266, 305, {-1019, 1247}, {-30, 275}},  // an3_04: the end: over stair 7
    {342, 0, 0, 2533, 772, {-714, 1819}, {-30, 742}},  // an4_01: start of the level
    {343, 2673, 525, 2534, 740, {-714, 1820}, {-30, 710}},  // an4_02: the upper, locked door: true height
    {345, 2783, -797, 2529, 1082, {-714, 1815}, {-30, 1052}},  // an4_04: the lower door: below 3
    {352, 5562, -857, 499, 260, {-250, 249}, {-30, 230}},  // an4_11: down the pipe at the right end
    {344, 4167, 1355, 3540, 580, {-1819, 1721}, {-30, 550}},  // an4_03: the upper clouds of 3: above, door over door
    {350, 7847, 1605, 2500, 1380, {-700, 1800}, {-30, 1350}},  // an4_09: over the rainbow bridge
    {351, 10767, 2106, 1000, 260, {-500, 500}, {-30, 230}},  // an4_10: the shrine: true height
    {346, 5457, 525, 2534, 690, {-414, 2120}, {-30, 660}},  // an4_05: the locked door down on the left of 3: beside it
    {347, 2673, 2095, 4584, 1000, {-1064, 3520}, {-200, 800}},  // an4_06: upper left door of 5: above
    {348, 8241, 225, 1534, 807, {-714, 820}, {-30, 777}},  // an4_07: right door of 5: true height
    {349, 8241, -205, 1500, 280, {-250, 1250}, {-30, 250}},  // an4_08: right door of 5, the lower one of two
    {353, 5921, 55, 500, 380, {-250, 250}, {-30, 350}},  // an4_12: straight under the pipe
    {411, 0, 0, 2285, 230, {-1145, 1140}, {-30, 200}},  // mac_02: the town's floors are true over each other: the lifts have the same x in all of them
    {409, 200, 280, 1890, 230, {-945, 945}, {-30, 200}},  // mac_01: same x; lift from 2F
    {413, 445, 679, 1400, 230, {-700, 700}, {1470, 1700}},  // mac_02/tower: same map as 2F: true x; a little higher, for its lift comes from 2F and not from 3F
    {421, 195, -280, 1899, 230, {-950, 949}, {-30, 200}},  // mac_09: same x; lift from 2F
    {415, 265, -559, 1700, 230, {-855, 845}, {355, 585}},  // mac_04: the lift of 1F straight down (25 beside the same x)
    {416, -230, -838, 1500, 230, {-1350, 150}, {-30, 200}},  // mac_05: the lift of B1 straight down
    {453, 733, -1118, 925, 230, {-500, 425}, {-30, 200}},  // dan_01: the pipe of B2 straight down
    {414, 2535, -280, 800, 230, {-395, 405}, {-245, 245}},  // mac_03: behind the wall at the right of 1F; between town and outskirts, belongs to neither
    {434, 2535, -838, 420, 230, {-210, 210}, {-30, 200}},  // mac_30: its pipe goes down from B1: a card one floor lower at the free side of the town
    {412, 3585, 0, 2285, 230, {-1145, 1140}, {-30, 200}},  // mac_02/out: in front of 2F, same height: second column
    {410, 3785, 280, 1890, 230, {-945, 945}, {-30, 200}},  // mac_01/out: same x; pipe from 2F Outskirts
    {418, 3784, -280, 1846, 230, {-946, 900}, {-30, 200}},  // mac_06: same x; pipe from 2F Outskirts
    {419, 3815, -559, 1690, 230, {-840, 850}, {-30, 200}},  // mac_07: the pipe of 1F Outskirts straight down
    {417, 3868, -838, 1700, 230, {-850, 850}, {-30, 200}},  // mac_05/out: the pipe of B1 Outskirts straight down
    {420, 3055, -559, 450, 230, {-200, 250}, {-30, 200}},  // mac_08: under 1F Outskirts, where the hole ends; no way to B1 Outskirts, so a card with its letter
    {424, 0, 0, 2285, 230, {-1145, 1140}, {-30, 200}},  // mac_12: the town's floors are true over each other: the lifts have the same x in all of them
    {426, 50, 679, 2235, 230, {-1095, 1140}, {1470, 1700}},  // mac_12/tower: same map as 2F: true x
    {422, 200, 280, 1895, 230, {-945, 950}, {-30, 200}},  // mac_11: same x; lift from 2F
    {433, 210, -280, 1880, 230, {-945, 935}, {-30, 200}},  // mac_19: same x; lift from 2F. Seen from behind, as the player sees it
    {427, 297, -559, 1703, 230, {-848, 855}, {355, 585}},  // mac_14: same x; lift from 1F
    {428, 1000, -838, 1495, 230, {-145, 1350}, {-30, 200}},  // mac_15: same x; lift from B1
    {454, 607, -1118, 925, 230, {-500, 425}, {-30, 200}},  // dan_41: the pipe of B2 straight down
    {455, 2535, -280, 800, 230, {-395, 405}, {-30, 200}},  // mac_03: behind the wall of 1F; between the two towns
    {425, -2535, 0, 2285, 230, {-1145, 1140}, {-30, 200}},  // mac_12/out: in front of 2F, same height: second column
    {423, -2335, 280, 1895, 230, {-945, 950}, {-30, 200}},  // mac_11/out: same x; pipe from the front of 2F
    {430, -2295, -280, 1855, 230, {-905, 950}, {-30, 200}},  // mac_16: same x; pipe from 2F Outskirts
    {431, -2165, -559, 1690, 230, {-850, 840}, {-30, 200}},  // mac_17: the pipe of 1F Outskirts straight down
    {429, -2228, -838, 1700, 230, {-850, 850}, {-150, 80}},  // mac_15/out: the pipe of B1 Outskirts straight down
    {432, -1228, -1118, 550, 230, {-250, 300}, {-30, 200}},  // mac_18: the cave under the holes
    {159, 0, 0, 4873, 345, {-1998, 2875}, {-55, 290}},  // gn1_01: start of the level
    {160, 1843, 505, 2615, 755, {-1375, 1240}, {-30, 725}},  // gn1_02: the gate in the back wall: above, door over door
    {163, 4337, -470, 420, 380, {-235, 185}, {-30, 350}},  // gn1_05: straight under the pipe
    {161, -403, -785, 4490, 605, {-1840, 2650}, {-30, 575}},  // gn1_03: the pipe goes down: under the village, with a distance, for it is not the way from there
    {162, 4708, 445, 499, 260, {-254, 245}, {-30, 230}},  // gn1_04: the pipe at the right end goes down: lower than 2, at the free side
    {165, 0, 0, 3495, 2118, {-1745, 1750}, {-30, 2088}},  // gn2_02: the middle of the level: every other room hangs on it
    {164, -2883, -600, 2633, 740, {-1983, 650}, {-30, 710}},  // gn2_01: one comes from the left: true height
    {166, 3745, 0, 1983, 260, {-993, 990}, {-30, 230}},  // gn2_03: door at the right: same ground
    {167, -2483, 530, 1993, 480, {-993, 1000}, {-30, 450}},  // gn2_04: door in the back wall over the raised hill: above, at the free side
    {168, 1745, -720, 900, 630, {-500, 400}, {-30, 600}},  // gn2_05: straight under the yellow block
    {169, 954, -470, 420, 260, {-210, 209}, {-30, 230}},  // gn2_06: straight under the crater
    {181, 0, 0, 2700, 1246, {-300, 5100}, {-983, 1510}},  // gn3_13: mine cart 3, from the upper right to the lower left
    {171, 2840, 712, 1450, 1040, {-600, 850}, {-30, 1010}},  // gn3_03: its left door is where mine cart 3 begins: true height
    {170, 577, 1532, 2123, 279, {-948, 1175}, {-30, 249}},  // gn3_01: the pipe at its right end goes down to the upper left of 2
    {183, 4114, -258, 5550, 880, {-2750, 2800}, {-230, 650}},  // gn3_15: straight under the pipe at the lower right of 2
    {184, 6112, 712, 3550, 815, {-750, 2800}, {-130, 685}},  // gn3_16: up the steps, door over door
    {178, 2914, 172, 950, 390, {-650, 300}, {-30, 360}},  // gn3_10: under the cracked floor of 2
    {182, 0, -750, 4000, 490, {-1900, 2100}, {-30, 460}},  // gn3_14: mine cart 3 ends here: below, lower than the corridor beside it
    {177, 4250, -608, 750, 260, {-300, 450}, {-30, 230}},  // gn3_09: behind the yellow block in the middle
    {173, 6663, -608, 1001, 260, {-501, 500}, {-30, 230}},  // gn3_05: straight under the pipe
    {172, 7914, -608, 501, 260, {-251, 250}, {-30, 230}},  // gn3_04: behind the rock: beside 9
    {179, 2500, -1005, 5000, 165, {-5000, 5000}, {-30, 300}},  // gn3_11: mine cart 1, from the middle door of 7
    {174, 7640, -1620, 1550, 740, {-1150, 400}, {-30, 710}},  // gn3_06: where the cart ends with the flip: at its right end
    {175, 0, -1175, 420, 260, {-214, 205}, {-30, 230}},  // gn3_07: where the cart ends without the flip, half way: by itself
    {180, 0, -1641, 5000, 376, {-5000, 5000}, {-170, 582}},  // gn3_12: mine cart 2, from the door at the right end of 7
    {176, 5140, -1936, 1950, 530, {-1050, 900}, {95, 625}},  // gn3_08: where mine cart 2 ends
    {186, 0, 0, 1550, 940, {-1175, 375}, {-30, 910}},  // gn4_02: the hub
    {185, -103, 1090, 2240, 568, {-650, 1590}, {-30, 538}},  // gn4_01: the floor pipe of 1 ends on its top: above, pipe over pipe
    {187, 1690, 375, 448, 260, {-225, 223}, {-30, 230}},  // gn4_03: the locked doors on the right: true height
    {198, 2277, 1315, 576, 260, {-250, 326}, {-30, 230}},  // gn4_14: door at the right end: true height
    {201, 2300, 905, 447, 260, {-224, 223}, {-30, 230}},  // gn4_17: down the small pipe: by itself, for it has no door to its neighbours
    {199, 2993, 965, 1950, 680, {-1050, 900}, {-30, 650}},  // gn4_15: next on the way
    {200, 4025, 1795, 600, 260, {-300, 300}, {-30, 230}},  // gn4_16: door in the back wall: above
    {188, 1050, -350, 500, 260, {-250, 250}, {-30, 230}},  // gn4_04: straight under the pipe
    {189, 1690, -350, 500, 260, {-250, 250}, {-30, 230}},  // gn4_05: next on the way
    {190, 2330, -350, 500, 260, {-250, 250}, {-30, 230}},  // gn4_06: next on the way
    {191, 1025, -700, 500, 260, {-250, 250}, {-30, 230}},  // gn4_07: straight under the pipe
    {192, 1665, -700, 500, 260, {-250, 250}, {-30, 230}},  // gn4_08: straight under the pipe
    {193, 2305, -700, 500, 260, {-250, 250}, {-30, 230}},  // gn4_09: straight under the pipe
    {194, -1040, 575, 900, 260, {-650, 250}, {-30, 230}},  // gn4_10: white door high on the left: true height
    {195, -2040, 575, 750, 321, {-350, 400}, {-30, 291}},  // gn4_11: behind the locked door on the left
    {196, -2640, -5, 1250, 490, {-700, 550}, {-30, 460}},  // gn4_12: straight under the pipe
    {197, -1250, 69, 500, 260, {-250, 250}, {-30, 230}},  // gn4_13: pipe at the right end
    {0, 0, 0, 2665, 334, {-1415, 1250}, {-30, 304}},  // he1_01: start of the level
    {5, 3615, -200, 450, 260, {-251, 199}, {-30, 230}},  // he1_06: the house at the right end of 1; apart, for signs of 1 stand at that end, and lower, for its name
    {2, 1540, -350, 425, 260, {-200, 225}, {-30, 230}},  // he1_03: straight under the pipe
    {1, 1370, 554, 4496, 260, {-2896, 1600}, {-30, 230}},  // he1_02: the door in the middle of the back wall: behind, so above, door over door
    {3, 6006, 554, 3996, 290, {-2896, 1100}, {-30, 260}},  // he1_04: next on the way
    {4, 0, 934, 6000, 930, {-2900, 3100}, {-30, 900}},  // he1_05: the row is full: the way goes on in the next one
    {6, 0, 0, 2499, 1040, {-800, 1699}, {-30, 1010}},  // he2_01: start of the level
    {7, 2639, 915, 2155, 720, {-810, 3500}, {-30, 1410}},  // he2_02: the high door at the right end: true height
    {8, 4934, 1523, 3994, 332, {-2244, 1750}, {-57, 275}},  // he2_03: door at the top of the climb: true height
    {9, 5236, 2065, 420, 260, {-219, 201}, {-30, 230}},  // he2_04: house behind the street: above its door
    {10, 7596, 2065, 420, 260, {-196, 224}, {-30, 230}},  // he2_05: house behind the street: above its door
    {11, 7028, 1083, 1000, 260, {-500, 500}, {-30, 230}},  // he2_06: straight under the pipe in the third house
    {14, 8168, 1083, 420, 260, {-210, 210}, {-30, 230}},  // he2_09: next on the way
    {12, 8278, 643, 600, 260, {-300, 300}, {-30, 230}},  // he2_07: the hidden second door: below, for it stands in the middle of 9
    {13, 6358, 1083, 420, 260, {-210, 210}, {-30, 230}},  // he2_08: its pipe goes down between two houses, beside the other: the free place under the street
    {15, 0, 0, 5018, 260, {-2509, 2509}, {-80, 180}},  // he3_01: start of the level
    {16, 5158, 0, 4008, 260, {-2004, 2004}, {-80, 180}},  // he3_02: door at the right end of 1
    {17, 7112, -720, 1600, 630, {-50, 1550}, {-30, 600}},  // he3_02/path: the hidden path in front of 2: in front, so below
    {18, 2355, 420, 4008, 465, {-2004, 2004}, {-80, 385}},  // he3_03: behind the red palm tree: door over door. 70 more, for room 6 lies lower
    {19, 6503, 470, 704, 260, {-104, 600}, {-30, 230}},  // he3_04: next on the way
    {20, 7807, 360, 500, 260, {-250, 250}, {-30, 230}},  // he3_05: the pipe goes down: lower than 4, at the free side
    {21, 6103, 1075, 2506, 390, {-1003, 1503}, {-30, 360}},  // he3_06: door in the back wall: above
    {22, 4462, 1325, 1501, 260, {-752, 749}, {-30, 230}},  // he3_07: high door at the left end: true height
    {23, 7256, 1555, 2625, 430, {-1000, 1625}, {-30, 400}},  // he3_08: door in the back wall: above
    {24, 0, 0, 1500, 260, {-750, 750}, {-30, 230}},  // he4_01: start of the level
    {25, 1640, -50, 1774, 380, {-850, 924}, {-80, 300}},  // he4_02: door at the right end of 1, arrives at the left end
    {26, 3664, -25, 1700, 260, {-850, 850}, {-30, 230}},  // he4_03: next on the way, arrives at the left end
    {27, 5504, 0, 600, 260, {-350, 250}, {-30, 230}},  // he4_04: door high at the right end of 3
    {28, 0, 570, 1500, 330, {-750, 750}, {-30, 300}},  // he4_05: the row is full: the way goes on in the next one. Further in, so above: the level ends at the surface. 150 more, for room 7 lies that much lower than its door
    {35, 1640, 420, 650, 340, {-400, 250}, {-30, 310}},  // he4_12: lower door at the right end of 5
    {29, 1295, 990, 500, 390, {-250, 250}, {-30, 360}},  // he4_06: upper door at the right end of 5: door over door
    {30, 2540, 545, 2050, 260, {-1000, 1050}, {-30, 230}},  // he4_07: next on the way, same height
    {31, 4840, 545, 1200, 1030, {-600, 600}, {-980, 50}},  // he4_08: next on the way: one arrives at the bottom of the shaft
    {32, 2295, 1145, 1250, 640, {-600, 650}, {-30, 610}},  // he4_09: true height of the door half way up the shaft; the free place there is over 7 and 8
    {33, 2470, 1965, 3000, 260, {-1500, 1500}, {-30, 230}},  // he4_10: the pipe goes straight up into its ground
    {34, 5720, 1815, 1200, 290, {-600, 600}, {-30, 260}},  // he4_11: next on the way, same height
    {354, 0, 0, 2041, 260, {-1044, 997}, {-30, 230}},  // ls1_01: start of the level
    {355, 2181, 0, 2000, 260, {-1000, 1000}, {-30, 230}},  // ls1_02: next on the way
    {356, 4321, 0, 2501, 840, {-1250, 1251}, {-30, 810}},  // ls1_03: next on the way
    {357, 4421, 930, 1299, 260, {-400, 899}, {120, 380}},  // ls1_04: door in the back wall of the landing: above
    {358, 6962, 700, 1250, 340, {-600, 650}, {-30, 310}},  // ls1_05: top of the stairs: true height
    {359, 6488, 1130, 2000, 370, {-1000, 1000}, {-30, 340}},  // ls1_06: door on the high ledge: above
    {360, 8572, 200, 2500, 260, {-1250, 1250}, {-30, 230}},  // ls1_07: down the pipe: lower than 5, for it is not behind its locked door
    {361, 0, 1660, 4000, 260, {-2000, 2000}, {-30, 230}},  // ls1_08: the row is full: the way goes on in the next one
    {362, 4140, 1660, 2501, 840, {-1250, 1251}, {-30, 810}},  // ls1_09: next on the way
    {363, 6781, 2360, 2500, 1139, {-1250, 1250}, {-30, 1109}},  // ls1_10: top of the stairs: true height
    {364, 9421, 3359, 750, 260, {-350, 400}, {-30, 230}},  // ls1_11: top of the stairs: true height
    {365, 10311, 3359, 1000, 260, {-500, 500}, {-30, 230}},  // ls1_12: next on the way
    {366, 0, 0, 4000, 260, {-2000, 2000}, {-30, 230}},  // ls2_01: start of the level
    {367, 4140, 0, 600, 530, {-300, 300}, {-30, 500}},  // ls2_02: next on the way
    {368, 4143, -410, 900, 260, {-450, 450}, {-30, 230}},  // ls2_03: down the hole, straight under 2. 60 more, for 6 is higher
    {369, 2753, -410, 1250, 260, {-650, 600}, {-30, 230}},  // ls2_04: left door
    {370, 5183, -410, 1250, 260, {-650, 600}, {-30, 230}},  // ls2_05: right door
    {371, 6783, -350, 600, 265, {-300, 300}, {-30, 235}},  // ls2_06: its pipes come up from 3: higher than 3, at the free side
    {372, 4880, 0, 2500, 1030, {-1250, 1250}, {-30, 1000}},  // ls2_07: the locked door
    {373, 0, 730, 2500, 260, {-1250, 1250}, {-30, 230}},  // ls2_08: door in the back wall half way up: by itself, over the start
    {374, 7520, 700, 2000, 260, {-1000, 1000}, {-30, 230}},  // ls2_09: top of the stairs: true height
    {375, 7830, 350, 500, 260, {-250, 250}, {-30, 230}},  // ls2_10: straight under the first trapdoor
    {377, 8830, 350, 500, 260, {-250, 250}, {-30, 230}},  // ls2_12: straight under the third trapdoor
    {376, 8331, 0, 500, 260, {-250, 250}, {-30, 230}},  // ls2_11: straight under the second trapdoor, lower, for the three are as wide as their traps are apart
    {378, -120, 1120, 600, 260, {-300, 300}, {-30, 230}},  // ls2_13: the row is full: the way goes on in the next one
    {379, 620, 1120, 1000, 260, {-500, 500}, {-30, 230}},  // ls2_14: next on the way
    {380, 1760, 1120, 1000, 260, {-500, 500}, {-30, 230}},  // ls2_15: next on the way
    {381, 2900, 1120, 1000, 260, {-500, 500}, {-30, 230}},  // ls2_16: next on the way
    {382, 4040, 1120, 650, 260, {-300, 350}, {-30, 230}},  // ls2_17: next on the way
    {383, 4830, 1120, 1000, 260, {-500, 500}, {-30, 230}},  // ls2_18: next on the way
    {384, 0, 0, 4000, 260, {-2000, 2000}, {-30, 230}},  // ls3_01: start of the level
    {385, 4140, 0, 1500, 280, {-750, 750}, {-30, 250}},  // ls3_02: next on the way
    {386, 5780, 50, 2500, 260, {-1250, 1250}, {-30, 230}},  // ls3_03: next on the way
    {387, 0, 460, 2501, 840, {-1250, 1251}, {-30, 810}},  // ls3_04: the row is full: the way goes on in the next one
    {388, 2641, 460, 750, 260, {-350, 400}, {-30, 230}},  // ls3_05: under the stairs
    {389, 3531, 460, 750, 260, {-350, 400}, {-30, 230}},  // ls3_06: next on the way
    {390, 4421, 460, 750, 260, {-350, 400}, {-30, 230}},  // ls3_07: next on the way
    {392, 5311, 460, 750, 260, {-350, 400}, {-30, 230}},  // ls3_09: the true door of 7
    {391, 6411, 460, 750, 260, {-350, 400}, {-30, 230}},  // ls3_08: the false door of 7: a trap, by itself
    {393, 2641, 1160, 1500, 330, {-750, 750}, {-30, 300}},  // ls3_10: top of the stairs: true height
    {394, 4281, 1220, 2500, 260, {-1250, 1250}, {-30, 230}},  // ls3_11: next on the way
    {395, 6921, 1220, 1000, 260, {-500, 500}, {-30, 230}},  // ls3_12: next on the way
    {396, 8061, 1220, 1000, 260, {-500, 500}, {-30, 230}},  // ls3_13: next on the way
    {397, 0, 0, 4000, 260, {-2000, 2000}, {-30, 230}},  // ls4_01: start of the level
    {408, 4140, 0, 750, 260, {-375, 375}, {-30, 230}},  // ls4_13: next on the way
    {398, 5030, -190, 2500, 780, {-1250, 1250}, {-120, 660}},  // ls4_03: the hidden door
    {399, 7670, 275, 2500, 765, {-1250, 1250}, {-105, 660}},  // ls4_04: door at the top right: true height
    {400, 8845, -205, 1500, 260, {-750, 750}, {-30, 230}},  // ls4_05: down the pipe
    {401, 0, 2680, 4000, 260, {-2000, 2000}, {-30, 230}},  // ls4_06: the row is full: the way goes on in the next one
    {402, 4140, 1249, 1999, 1539, {-1000, 999}, {-150, 1389}},  // ls4_07: first maze, seen from above
    {403, 6279, 1248, 2000, 1540, {-1000, 1000}, {-150, 1390}},  // ls4_08: second maze
    {404, 8419, 1249, 2000, 1539, {-1000, 1000}, {-150, 1389}},  // ls4_09: third maze
    {405, 0, 3140, 2501, 840, {-1250, 1251}, {-30, 810}},  // ls4_10: the row is full again: the last one
    {406, 2641, 3840, 1500, 260, {-750, 750}, {-30, 230}},  // ls4_11: top of the stairs: true height
    {407, 5291, 3510, 1247, 465, {-1219, 1275}, {-30, 900}},  // ls4_12: only seen in the story, from 11
    {36, 0, 0, 3650, 530, {-3150, 500}, {-190, 340}},  // mi1_01: start of the level
    {40, 3000, -350, 420, 260, {-210, 210}, {-30, 230}},  // mi1_05: under the pipe at the right end, clear of 3
    {43, 3790, 160, 1500, 380, {-1000, 500}, {-30, 350}},  // mi1_08: door at the right end: true height
    {44, 4418, 630, 446, 260, {-246, 200}, {-30, 230}},  // mi1_09: door in the back wall: above
    {46, 5430, 160, 3525, 260, {-1275, 2250}, {-30, 230}},  // mi1_11: next on the way
    {42, 2746, 620, 420, 260, {-210, 210}, {-30, 230}},  // mi1_07: down two pipes from 6
    {41, 2771, 970, 420, 260, {-210, 210}, {-30, 230}},  // mi1_06: straight over the pipe of 8
    {45, 0, 1020, 2496, 865, {-1246, 1250}, {-190, 675}},  // mi1_10: the row is full: the next one begins at the left, its pipe over the one of 7
    {39, 3441, 1020, 1041, 640, {-546, 495}, {-30, 610}},  // mi1_04: the yellow door, beside the doors at the right end of 6
    {37, 4732, 1020, 420, 465, {-210, 210}, {-30, 435}},  // mi1_02: behind the second and fifth door
    {38, 5402, 1020, 420, 465, {-210, 210}, {-30, 435}},  // mi1_03: behind the third and fourth door
    {47, 0, 0, 1500, 755, {-750, 750}, {-30, 725}},  // mi2_01: in front of the house
    {48, 1750, 50, 1500, 260, {-750, 750}, {-30, 230}},  // mi2_02: the door of the house; inside, so at its side
    {49, 3390, 50, 1250, 340, {-600, 650}, {-30, 310}},  // mi2_03: behind the curtain at the right end
    {54, 4780, 50, 750, 260, {-400, 350}, {-30, 230}},  // mi2_08: behind the locked door down on the right, same floor
    {53, 5840, -100, 1550, 320, {-750, 800}, {-180, 140}},  // mi2_07: behind the door down in the middle, same floor
    {57, 6324, -450, 500, 260, {-250, 250}, {-80, 180}},  // mi2_11: the pit: straight under its trap
    {50, 1640, 960, 850, 320, {-400, 450}, {-180, 140}},  // mi2_04: upstairs, first door
    {51, 2740, 960, 1250, 370, {-600, 650}, {-80, 290}},  // mi2_05: upstairs, second door
    {52, 4240, 960, 1451, 630, {-750, 701}, {-30, 600}},  // mi2_06: upstairs, third door
    {55, 1900, 610, 500, 260, {-250, 250}, {-80, 180}},  // mi2_09: the pit: straight under its trap
    {56, 3475, 610, 500, 260, {-250, 250}, {-80, 180}},  // mi2_10: the pit: straight under its trap
    {58, 0, 0, 1550, 880, {-800, 750}, {-30, 850}},  // mi3_01: the hall with all the doors
    {63, 1800, 0, 500, 260, {-250, 250}, {-30, 230}},  // mi3_06: door on 1F, right: true height
    {62, -750, 80, 500, 260, {-250, 250}, {-30, 230}},  // mi3_05: door on 2F, left: a little lower, so that 3 stands at 3F
    {59, -745, 430, 495, 260, {-245, 250}, {-30, 230}},  // mi3_02: door on 3F, left
    {61, 1800, 400, 1036, 260, {-518, 518}, {-30, 230}},  // mi3_04: door on 3F, right: true height
    {60, 606, 970, 995, 260, {-495, 500}, {-30, 230}},  // mi3_03: door on 3F, middle: above
    {64, 0, 0, 990, 330, {-495, 495}, {-30, 300}},  // mi4_01: start of the level
    {66, 1130, 0, 500, 310, {-250, 250}, {-30, 280}},  // mi4_03: door at the right end, same floor
    {68, 1770, -5, 600, 315, {-300, 300}, {-30, 285}},  // mi4_05: next door, same height
    {65, 575, 420, 490, 260, {-245, 245}, {-30, 230}},  // mi4_02: door in the back wall: above
    {67, 1315, 400, 600, 290, {-300, 300}, {-30, 260}},  // mi4_04: behind 1 and 2, where both ways meet
    {69, 2165, 400, 700, 390, {-300, 400}, {-30, 360}},  // mi4_06: up the stairs from 3 and from 4
    {72, 3005, 300, 745, 790, {-395, 350}, {-30, 760}},  // mi4_09: the upper door at the right end
    {70, 3890, 300, 600, 315, {-300, 300}, {-30, 285}},  // mi4_07: out of the closed cell: same height
    {71, 3890, 705, 600, 315, {-300, 300}, {-30, 285}},  // mi4_08: up the stairs on the left
    {73, 4630, 705, 600, 315, {-300, 300}, {-30, 285}},  // mi4_10: up the stairs on the right; beside 7
    {74, 5370, 880, 600, 315, {-300, 300}, {-30, 285}},  // mi4_11: upper door of 8 at the right end
    {78, 5375, 1285, 590, 315, {-295, 295}, {-30, 285}},  // mi4_15: up the stairs on the left
    {75, 6105, 1461, 750, 260, {-350, 400}, {-30, 230}},  // mi4_12: over the hidden stairs
    {76, 5979, 1811, 500, 260, {-250, 250}, {-30, 230}},  // mi4_13: door in the back wall: above
    {77, 6729, 1811, 500, 755, {-250, 250}, {-630, 125}},  // mi4_14: door in the back wall: above
    {119, 0, 0, 1250, 1280, {-650, 600}, {-30, 1250}},  // sp1_01: start of the level
    {120, 1390, 128, 4000, 332, {-2000, 2000}, {-30, 302}},  // sp1_02: the hole low on the right: true height
    {121, 5530, 128, 2000, 260, {-1000, 1000}, {-30, 230}},  // sp1_03: next on the way
    {122, 7670, 228, 1500, 260, {-750, 750}, {-30, 230}},  // sp1_04: next on the way
    {123, 5780, 578, 2000, 300, {-1000, 1000}, {-30, 270}},  // sp1_05: the row is full: the way goes on over it
    {124, 1500, 980, 3500, 298, {-1750, 1750}, {-31, 267}},  // sp1_06: the way on is at the left end; high enough for the planet under it
    {125, 2809, 550, 420, 340, {-210, 210}, {-30, 310}},  // sp1_07: straight under the pipe
    {126, 0, 0, 3516, 830, {-1766, 1750}, {-30, 800}},  // sp2_01: start of the level
    {128, 3656, 550, 3716, 1390, {-1800, 1916}, {-30, 1360}},  // sp2_03: door at the right end: true height
    {129, 7622, 800, 1330, 440, {-665, 665}, {-30, 410}},  // sp2_04: door at the foot of the mountain
    {132, 9092, 1100, 420, 260, {-210, 210}, {-30, 230}},  // sp2_07: high door at the right end
    {127, 1556, 920, 1010, 260, {-510, 500}, {-30, 230}},  // sp2_02: the locked door: above
    {134, 5418, 2030, 628, 260, {-312, 316}, {-30, 230}},  // sp2_09: straight over the pipe
    {131, 3300, 2030, 420, 260, {-210, 210}, {-30, 230}},  // sp2_06: house behind the village: above, clear of 10
    {135, 0, 2610, 4512, 340, {-762, 3750}, {-30, 310}},  // sp2_10: the row is full: the way goes on in the next one
    {130, 4652, 2610, 1603, 415, {-828, 775}, {-30, 385}},  // sp2_05: next on the way
    {133, 6395, 2885, 420, 260, {-210, 210}, {-30, 230}},  // sp2_08: the last house
    {136, 0, 0, 3800, 305, {-1750, 2050}, {-30, 275}},  // sp3_01: start of the level
    {137, 3940, -5, 1600, 296, {-850, 750}, {-30, 266}},  // sp3_02: the gate at the right end
    {138, 4620, 381, 750, 295, {-350, 400}, {-30, 265}},  // sp3_03: the second gate: above
    {139, 5790, -346, 1500, 1455, {-750, 750}, {-30, 1425}},  // sp3_04: the hole at the right end
    {140, 7430, 881, 1017, 325, {-512, 505}, {-30, 295}},  // sp3_05: the hole at the top right: true height
    {141, 7540, 149, 2000, 330, {-1000, 1000}, {-30, 300}},  // sp3_06: holes in the middle and low on the right: between their heights
    {142, 4640, -575, 500, 310, {-250, 250}, {-30, 280}},  // sp3_07: the hole low on the left
    {143, 0, 0, 993, 260, {-494, 499}, {-30, 230}},  // sp4_01: start of the level
    {144, 1133, 0, 1000, 315, {-500, 500}, {-30, 285}},  // sp4_02: next on the way
    {145, 2273, 0, 1000, 555, {-500, 500}, {-30, 525}},  // sp4_03: next on the way
    {148, 3523, 0, 650, 1540, {-300, 350}, {-30, 1510}},  // sp4_06: the door over lock 1; the tower stands on the same ground
    {149, 4313, 50, 743, 260, {-347, 396}, {-30, 230}},  // sp4_07: right door of the tower
    {157, 5196, 50, 1100, 260, {-550, 550}, {-30, 230}},  // sp4_16: behind lock 2
    {151, 6436, 50, 1000, 1055, {-500, 500}, {-30, 1025}},  // sp4_10: behind the hidden door
    {153, 7576, -200, 800, 640, {-450, 350}, {-30, 610}},  // sp4_12: door in the right wall: true height
    {156, 4611, -430, 499, 390, {-249, 250}, {-30, 360}},  // sp4_15: straight under the pipe
    {146, 1133, 405, 1000, 455, {-500, 500}, {20, 475}},  // sp4_04: the high door that only 3D shows: above it
    {147, 494, 555, 499, 260, {-250, 249}, {-30, 230}},  // sp4_05: left door, same height
    {150, 2383, 1150, 650, 390, {-300, 350}, {-30, 360}},  // sp4_08: left door high in the tower: true height
    {152, 6336, 1195, 499, 260, {-250, 249}, {-30, 230}},  // sp4_11: door in the ceiling: above it
    {154, 7085, 1195, 999, 260, {-500, 499}, {-30, 230}},  // sp4_13: behind lock 3
    {155, 8224, 1195, 499, 330, {-249, 250}, {-30, 300}},  // sp4_14: next on the way
    {158, 7600, 845, 500, 260, {-250, 250}, {-30, 230}},  // sp4_17: only the fight with Brobot: below, over it all of the page would be smaller
    {79, 0, 0, 4290, 820, {-2540, 1750}, {-160, 660}},  // ta1_01: start of the level
    {80, 1223, 910, 4467, 260, {-2267, 2200}, {-30, 230}},  // ta1_02: up the ladder: true direction, door over door
    {87, 5940, 810, 4003, 260, {-2003, 2000}, {-30, 230}},  // ta1_09: door at the right end: true height
    {81, 2728, -1345, 3825, 1255, {-1900, 1925}, {-480, 775}},  // ta1_03: down the hole between the red pipes
    {82, 4540, 0, 5413, 313, {-863, 4550}, {-30, 283}},  // ta1_04: up again behind the chasm: on the ground
    {84, 3929, -1695, 450, 260, {-200, 250}, {-30, 230}},  // ta1_06: straight under its pipe
    {86, 5003, -1695, 500, 260, {-250, 250}, {-30, 230}},  // ta1_08: straight under its pipe
    {85, 6243, -1875, 420, 440, {-210, 210}, {-30, 410}},  // ta1_07: straight under its pipe
    {83, 1978, -431, 500, 341, {-250, 250}, {-31, 310}},  // ta1_05: down from the strip behind the last pipe: under 1, at the free side
    {88, 0, 0, 4066, 1222, {-1766, 2300}, {-47, 1175}},  // ta2_01: start of the level
    {92, 4316, 459, 3012, 288, {-1762, 1250}, {-38, 250}},  // ta2_05: behind the door at the right end, over the free corner: as high as 2 it would seem to lie behind its wall
    {93, 7468, 467, 616, 260, {-319, 297}, {-30, 230}},  // ta2_06: pipe at the right end
    {89, 3748, -613, 2317, 523, {-1167, 1150}, {-30, 493}},  // ta2_02: straight under the pipe
    {90, 4891, -1490, 2000, 787, {-1150, 850}, {20, 807}},  // ta2_03: straight under the pipe
    {91, 7031, -1490, 500, 260, {-250, 250}, {-30, 230}},  // ta2_04: door at the right end
    {94, 0, 0, 1325, 2540, {-765, 560}, {-30, 2510}},  // ta3_01: the tree from outside
    {99, 1465, 1983, 450, 260, {-225, 225}, {-30, 230}},  // ta3_05: pipe at the right: true height
    {95, 3100, 0, 600, 2330, {-300, 300}, {-30, 2300}},  // ta3_02: inside the tree: beside its outside, or the page were twice as high
    {102, 2210, 1814, 750, 296, {-375, 375}, {-30, 266}},  // ta3_08: pipe to the left, under the ceiling: true height
    {96, 3100, 2500, 600, 260, {-300, 300}, {2270, 2530}},  // ta3_02/top: up the pipe through the ceiling
    {100, 3840, 1195, 1000, 260, {-500, 500}, {-30, 230}},  // ta3_06: pipe to the right: true height
    {101, 3840, 1700, 450, 260, {-250, 200}, {-30, 230}},  // ta3_07: pipe to the right, higher: true height
    {97, 5090, 1315, 3000, 1365, {-900, 2100}, {-230, 1135}},  // ta3_03: top of the tree: as high as the page allows, its end at the height of 4
    {98, 7397, 885, 715, 260, {-418, 297}, {-30, 230}},  // ta3_04: down the pipe, on the ground again
    {103, 0, 0, 1018, 260, {-518, 500}, {-30, 230}},  // ta4_01: start of the level, first floor
    {105, 1158, 0, 500, 260, {-250, 250}, {-30, 230}},  // ta4_03: door at the right end of 1
    {106, 1798, 0, 1500, 260, {-750, 750}, {-30, 230}},  // ta4_04: right door of 3
    {107, 3438, 0, 500, 490, {-250, 250}, {-30, 460}},  // ta4_05: right door of 4; climbs to the second floor
    {108, 1798, 350, 1500, 260, {-750, 750}, {-30, 230}},  // ta4_06: upper door of 5 leads left: true height, over 4
    {109, 1158, 350, 500, 490, {-250, 250}, {-30, 460}},  // ta4_07: left door of 7; climbs to the third floor
    {110, 1798, 700, 2000, 260, {-1000, 1000}, {-30, 230}},  // ta4_08: upper door of 8 leads right: true height, over 7
    {111, 3938, 700, 500, 260, {-250, 250}, {-30, 230}},  // ta4_09: over the bridge at the right end
    {112, 4578, 700, 420, 260, {-210, 210}, {-30, 230}},  // ta4_10: right door of 10
    {116, 4188, 0, 750, 260, {-350, 400}, {-30, 230}},  // ta4_13: behind the big door of 4, same floor: a card at the free end of the first floor
    {117, 4188, 350, 950, 260, {-350, 600}, {20, 280}},  // ta4_14: behind the middle door of 7, same floor: a card at the free end of the second floor
    {113, 5278, 400, 500, 260, {-300, 200}, {-30, 230}},  // ta4_11: right door of 12
    {114, 5278, 750, 500, 331, {-300, 200}, {869, 1200}},  // ta4_11/up: straight over the lift; at its true height, 900 up, all of the page would be smaller
    {104, 908, -350, 420, 260, {-185, 235}, {-30, 230}},  // ta4_02: straight under the pipe of 1
    {115, 1483, -354, 1500, 264, {-750, 750}, {-39, 225}},  // ta4_12: straight under the pipe of 3
    {118, 3233, -454, 500, 260, {-250, 250}, {-80, 180}},  // ta4_15: where the falls of 10 and 13 end, and its pipe goes up to 15: so a little below 15, at its free side; how deep the disc does not say
    {202, -1790, 0, 1650, 260, {-900, 750}, {-30, 230}},  // wa1_01: in front of the gates: no duel, so it stands out of the rows
    {203, 0, 0, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_02: the first gate
    {204, 1740, 0, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_03: the next gate
    {205, 3480, 0, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_04: the next gate
    {206, 5220, 0, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_05: the next gate
    {207, 6960, 0, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_06: the next gate
    {208, 0, -600, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_07: five gates in a row: the sixth begins the next one
    {209, 1740, -600, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_08: the next gate
    {210, 3480, -600, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_09: the next gate
    {211, 5220, -600, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_10: the next gate
    {212, 6960, -600, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_11: the next gate
    {213, 0, -1200, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_12: five gates in a row: the sixth begins the next one
    {214, 1740, -1200, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_13: the next gate
    {215, 3480, -1200, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_14: the next gate
    {216, 5220, -1200, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_15: the next gate
    {217, 6960, -1200, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_16: the next gate
    {218, 0, -1800, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_17: five gates in a row: the sixth begins the next one
    {219, 1740, -1800, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_18: the next gate
    {220, 3480, -1800, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_19: the next gate
    {221, 5220, -1800, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_20: the next gate
    {222, 6960, -1800, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_21: the next gate
    {223, 0, -2400, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_22: five gates in a row: the sixth begins the next one
    {224, 1740, -2400, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_23: the next gate
    {225, 3480, -2400, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_24: the next gate
    {226, 5220, -2400, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_25: the next gate
    {227, 6960, -2400, 1600, 260, {-800, 800}, {-30, 230}},  // wa1_26: the next gate
    {229, 0, 0, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_01: the first gate
    {230, 1740, 0, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_02: the next gate
    {231, 3480, 0, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_03: the next gate
    {232, 5220, 0, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_04: the next gate
    {233, 6960, 0, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_05: the next gate
    {234, 0, -600, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_06: five gates in a row: the sixth begins the next one
    {235, 1740, -600, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_07: the next gate
    {236, 3480, -600, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_08: the next gate
    {237, 5220, -600, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_09: the next gate
    {238, 6960, -600, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_10: the next gate
    {239, 0, -1200, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_11: five gates in a row: the sixth begins the next one
    {240, 1740, -1200, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_12: the next gate
    {241, 3480, -1200, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_13: the next gate
    {242, 5220, -1200, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_14: the next gate
    {243, 6960, -1200, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_15: the next gate
    {244, 0, -1800, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_16: five gates in a row: the sixth begins the next one
    {245, 1740, -1800, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_17: the next gate
    {246, 3480, -1800, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_18: the next gate
    {247, 5220, -1800, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_19: the next gate
    {248, 6960, -1800, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_20: the next gate
    {249, 0, -2400, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_21: five gates in a row: the sixth begins the next one
    {250, 1740, -2400, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_22: the next gate
    {251, 3480, -2400, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_23: the next gate
    {252, 5220, -2400, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_24: the next gate
    {253, 6960, -2400, 1600, 260, {-800, 800}, {-30, 230}},  // wa2_25: the next gate
    {254, 0, 0, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_01: the first gate
    {255, 1740, 0, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_02: the next gate
    {256, 3480, 0, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_03: the next gate
    {257, 5220, 0, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_04: the next gate
    {258, 6960, 0, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_05: the next gate
    {259, 0, -600, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_06: five gates in a row: the sixth begins the next one
    {260, 1740, -600, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_07: the next gate
    {261, 3480, -600, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_08: the next gate
    {262, 5220, -600, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_09: the next gate
    {263, 6960, -600, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_10: the next gate
    {264, 0, -1200, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_11: five gates in a row: the sixth begins the next one
    {265, 1740, -1200, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_12: the next gate
    {266, 3480, -1200, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_13: the next gate
    {267, 5220, -1200, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_14: the next gate
    {268, 6960, -1200, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_15: the next gate
    {269, 0, -1800, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_16: five gates in a row: the sixth begins the next one
    {270, 1740, -1800, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_17: the next gate
    {271, 3480, -1800, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_18: the next gate
    {272, 5220, -1800, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_19: the next gate
    {273, 6960, -1800, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_20: the next gate
    {274, 0, -2400, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_21: five gates in a row: the sixth begins the next one
    {275, 1740, -2400, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_22: the next gate
    {276, 3480, -2400, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_23: the next gate
    {277, 5220, -2400, 1600, 260, {-800, 800}, {-30, 230}},  // wa3_24: the next gate
    {278, 6960, -2400, 1600, 350, {-800, 800}, {-30, 320}},  // wa3_25: the next gate
    {279, 0, 0, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_01: the first gate
    {280, 1740, 0, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_02: the next gate
    {281, 3480, 0, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_03: the next gate
    {282, 5220, 0, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_04: the next gate
    {283, 6960, 0, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_05: the next gate
    {284, 0, -600, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_06: five gates in a row: the sixth begins the next one
    {285, 1740, -600, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_07: the next gate
    {286, 3480, -600, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_08: the next gate
    {287, 5220, -600, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_09: the next gate
    {288, 6960, -600, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_10: the next gate
    {289, 0, -1200, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_11: five gates in a row: the sixth begins the next one
    {290, 1740, -1200, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_12: the next gate
    {291, 3480, -1200, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_13: the next gate
    {292, 5220, -1200, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_14: the next gate
    {293, 6960, -1200, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_15: the next gate
    {294, 0, -1800, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_16: five gates in a row: the sixth begins the next one
    {295, 1740, -1800, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_17: the next gate
    {296, 3480, -1800, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_18: the next gate
    {297, 5220, -1800, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_19: the next gate
    {298, 6960, -1800, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_20: the next gate
    {299, 0, -2400, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_21: five gates in a row: the sixth begins the next one
    {300, 1740, -2400, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_22: the next gate
    {301, 3480, -2400, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_23: the next gate
    {302, 5220, -2400, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_24: the next gate
    {303, 6960, -2400, 1600, 260, {-800, 800}, {-30, 230}},  // wa4_25: the next gate
    {304, 8700, -2410, 1000, 260, {-500, 500}, {-40, 220}},  // wa4_26: behind the last gate: no duel, so it stands out of the rows
};
constexpr MapWay kMapWays[] = {
    {346, "", 1, true, {{625, 0, -150}, {-1051, 0, -146}}},  // an1_01 an1_02
    {347, "", 1, true, {{1099, 0, -146}, {-1150, 2000, -250}}},  // an1_02 an1_03
    {348, "", 1, true, {{1150, 2000, -250}, {-850, 0, -150}}},  // an1_03 an1_04
    {349, "", 1, true, {{850, 100, -150}, {-200, 0, -150}}},  // an1_04 an1_05
    {350, "", 1, true, {{1099, 275, -146}, {-400, 0, -100}}},  // an1_02 an1_08
    {351, "", 2, false, {{0, 0, -48}, {-1550, 0, -600}}},  // an1_03 an1_06
    {352, "B", 0, true, {{450, 0, 410}, {-700, 200, -125}}},  // an1_06 an1_07
    {353, "", 2, true, {{275, 50, 460}, {-225, 0, 0}}},  // an1_06 an1_09
    {354, "A", 0, true, {{-1225, 225, 4}, {-225, 175, 0}}},  // an1_02 an1_10
    {355, "", 2, true, {{564, 80, -160}, {-225, 0, 0}}},  // an1_02 an1_11
    {356, "", 0, true, {{798, 105, 0}, {0, 0, 0}}},  // an1_04 mac_02
    {357, "", 0, true, {{196, 22, 0}, {0, 0, 0}}},  // an1_05 an2_01
    {358, "a", 0, true, {{750, 450, 4}, {664, 347, -160}}},  // an1_02 an1_02
    {359, "b", 0, true, {{343, 65, -160}, {324, 352, -160}}},  // an1_02 an1_02
    {360, "", 1, true, {{250, 0, -98}, {-199, 0, -148}}},  // an2_01 an2_02
    {361, "", 1, true, {{200, 1450, -148}, {-250, 0, -98}}},  // an2_02 an2_03
    {362, "", 1, true, {{300, 0, -98}, {-400, 0, -126}}},  // an2_03 an2_04
    {363, "A", 0, true, {{25, 0, -98}, {0, 0, -149}}},  // an2_03 an2_05
    {364, "", 1, true, {{265, 3400, 0}, {-225, 0, -25}}},  // an2_05 an2_10
    {365, "B", 0, true, {{200, 4301, -149}, {300, 0, -98}}},  // an2_05 an2_06
    {366, "", 1, true, {{-250, 0, -98}, {200, 0, -100}}},  // an2_06 an2_07
    {367, "C", 0, true, {{25, 0, -98}, {-201, 0, -98}}},  // an2_06 an2_08
    {368, "F", 0, true, {{3475, 1000, -98}, {-600, 0, -150}}},  // an2_08 an2_09
    {369, "D", 0, true, {{80, 0, -2}, {251, 150, 2}}},  // an2_07 an2_01
    {370, "E", 0, true, {{-30, 0, -2}, {-250, 150, 2}}},  // an2_07 an2_03
    {371, "", 0, true, {{550, 45, 0}, {0, 0, 0}}},  // an2_09 an3_01
    {372, "G", 0, true, {{550, 3224, -200}, {-550, 0, -200}}},  // an3_01 an3_12
    {373, "H", 0, true, {{-500, 4325, -200}, {-600, 0, -200}}},  // an3_12 an3_13
    {374, "J", 0, true, {{0, 2375, -200}, {-300, 0, -200}}},  // an3_13 an3_02
    {375, "L", 0, true, {{650, 2050, -200}, {0, 0, -199}}},  // an3_02 an3_03
    {376, "P", 0, true, {{-100, 3759, -199}, {550, 0, -200}}},  // an3_03 an3_14
    {377, "T", 0, true, {{-550, 2600, -200}, {750, 0, -200}}},  // an3_14 an3_15
    {378, "V", 0, true, {{1, 6746, -200}, {-850, 0, -150}}},  // an3_15 an3_04
    {379, "", 1, true, {{625, 850, -200}, {-250, 0, -100}}},  // an3_13 an3_05
    {380, "K", 0, true, {{-300, 650, -200}, {425, 0, -100}}},  // an3_02 an3_06
    {381, "N", 0, true, {{450, 1276, -200}, {-850, 0, -150}}},  // an3_02 an3_08
    {382, "M", 0, true, {{-850, 2000, 398}, {250, 0, -100}}},  // an3_02 an3_07
    {383, "Q", 0, true, {{-450, 0, -199}, {250, 0, -100}}},  // an3_03 an3_09
    {384, "R", 0, true, {{150, 299, -199}, {-150, 0, -100}}},  // an3_03 an3_11
    {385, "S", 0, true, {{600, 750, 398}, {-250, 0, -100}}},  // an3_03 an3_10
    {386, "U", 0, true, {{-675, 2409, 0}, {-400, 680, 0}}},  // an3_15 an3_02
    {387, "", 0, true, {{324, 46, 0}, {0, 0, 0}}},  // an3_04 an4_01
    {388, "E", 0, true, {{1650, 100, -125}, {-601, 0, -150}}},  // an4_01 an4_04
    {389, "", 1, true, {{1600, 525, -150}, {-600, 0, -150}}},  // an4_01 an4_02
    {390, "", 2, true, {{949, 600, -150}, {-1650, 0, -150}}},  // an4_02 an4_03
    {391, "G", 0, true, {{-250, 0, -150}, {199, 200, -145}}},  // an4_02 an4_05
    {392, "H", 0, true, {{-50, 550, -145}, {-1064, 0, -150}}},  // an4_05 an4_06
    {393, "L", 0, true, {{1650, 225, -145}, {-150, 0, -150}}},  // an4_05 an4_08
    {394, "K", 0, true, {{1680, 200, -298}, {-600, 500, -150}}},  // an4_05 an4_07
    {395, "", 2, true, {{125, 50, -15}, {-175, 50, 0}}},  // an4_05 an4_12
    {396, "F", 0, true, {{1725, 50, 0}, {-175, 0, 4}}},  // an4_04 an4_11
    {397, "", 1, true, {{1450, 250, -150}, {-600, 0, -200}}},  // an4_03 an4_09
    {398, "J", 0, true, {{1375, 500, -200}, {-400, 0, -149}}},  // an4_09 an4_10
    {462, "A", 0, true, {{0, 0, -300}, {-600, 1500, -300}}},  // mac_02 mac_02/tower
    {463, "", 2, true, {{700, 0, -351}, {700, 0, -352}}},  // mac_02 mac_01
    {464, "", 2, true, {{-700, 0, -351}, {-700, 0, 2005}}},  // mac_02 mac_09
    {465, "", 2, true, {{-275, 0, 2005}, {-250, 400, -196}}},  // mac_09 mac_04
    {466, "", 2, true, {{-750, 400, -196}, {-750, 0, -1396}}},  // mac_04 mac_05
    {467, "C", 0, false, {{0, 0, 95}, {0, 0, 95}}},  // mac_02 mac_02/out
    {468, "", 2, true, {{-825, 126, 250}, {-775, 31, 250}}},  // mac_02/out mac_01/out
    {469, "", 2, true, {{750, 31, 1550}, {750, 0, 0}}},  // mac_02/out mac_06
    {470, "", 2, true, {{-800, 31, 0}, {-725, 0, 100}}},  // mac_06 mac_07
    {471, "G", 0, true, {{101, -150, 598}, {0, 150, 2}}},  // mac_06 mac_08
    {472, "", 2, true, {{75, 30, 100}, {12, 0, 75}}},  // mac_07 mac_05/out
    {473, "F", 0, false, {{0, 200, -1298}, {0, 200, -475}}},  // mac_05 mac_05/out
    {474, "", 2, false, {{75, 30, -1248}, {-38, 400, -5}}},  // mac_05 dan_01
    {475, "B", 0, false, {{-1100, 31, -102}, {-1200, 30, -1250}}},  // mac_02 mac_05
    {476, "", 0, false, {{1100, 31, -102}, {0, 0, 0}}},  // mac_02 mac_12
    {477, "D", 0, false, {{0, 0, 751}, {-395, 0, 125}}},  // mac_09 mac_03
    {478, "", 0, false, {{405, 0, -125}, {0, 0, 0}}},  // mac_03 mac_19
    {479, "E", 0, true, {{-450, 475, -900}, {0, 30, 175}}},  // mac_04 mac_30
    {480, "", 2, true, {{-700, 0, -2005}, {700, -1, -351}}},  // mac_19 mac_12
    {481, "", 2, true, {{-700, -1, -351}, {-700, 0, -352}}},  // mac_12 mac_11
    {482, "A", 0, true, {{0, 0, -300}, {599, 1500, -300}}},  // mac_12 mac_12/tower
    {483, "", 2, true, {{-275, 0, -2005}, {250, 400, -195}}},  // mac_19 mac_14
    {484, "", 2, true, {{750, 400, -195}, {750, 0, -1396}}},  // mac_14 mac_15
    {485, "", 2, true, {{-75, 30, -1248}, {-38, 400, -5}}},  // mac_15 dan_41
    {486, "C", 0, true, {{-250, -1, -150}, {-250, -1, -150}}},  // mac_12 mac_12/out
    {487, "D", 0, true, {{825, 124, 250}, {775, 31, 250}}},  // mac_12 mac_11/out
    {488, "", 2, true, {{-750, 30, 1550}, {-750, 0, 0}}},  // mac_12/out mac_16
    {489, "", 2, true, {{800, 29, 0}, {725, 0, 100}}},  // mac_16 mac_17
    {490, "", 2, true, {{-75, 30, 100}, {-12, 0, 75}}},  // mac_17 mac_15/out
    {491, "F", 0, true, {{0, 200, -1298}, {0, 200, 75}}},  // mac_15 mac_15/out
    {492, "", 2, true, {{425, -150, 75}, {25, 300, 75}}},  // mac_15/out mac_18
    {493, "E", 0, true, {{0, 0, -751}, {395, 0, -125}}},  // mac_19 mac_03
    {494, "", 0, true, {{395, 0, 125}, {0, 0, 0}}},  // mac_03 mac_09
    {495, "B", 0, false, {{1100, 30, -102}, {1200, 30, -1251}}},  // mac_12 mac_15
    {496, "", 0, false, {{-1100, 30, -102}, {0, 0, 0}}},  // mac_12 mac_02
    {186, "", 0, true, {{726, 251, -150}, {0, 0, 0}}},  // gn1_01 mac_02
    {187, "", 2, true, {{1826, 0, -150}, {605, 0, -150}}},  // gn1_01 gn1_02
    {188, "A", 0, true, {{-1225, 200, 0}, {-1700, 50, 0}}},  // gn1_02 gn1_03
    {189, "B", 0, true, {{1125, 50, 0}, {-225, 90, 0}}},  // gn1_02 gn1_04
    {190, "", 2, true, {{2449, 30, -2}, {-125, 240, 0}}},  // gn1_01 gn1_05
    {191, "", 2, true, {{120, 50, 0}, {2675, 180, 0}}},  // gn1_05 gn1_01
    {192, "", 0, true, {{2524, 150, -75}, {0, 0, 0}}},  // gn1_03 gn2_01
    {193, "a", 0, true, {{1150, 50, 0}, {1100, 91, -170}}},  // gn1_03 gn1_03
    {194, "b", 0, true, {{1825, 50, 0}, {1900, 95, -170}}},  // gn1_03 gn1_03
    {195, "A", 0, true, {{525, 600, -150}, {-900, 0, -150}}},  // gn2_01 gn2_02
    {196, "C", 0, true, {{-1400, 175, -150}, {-875, 300, -150}}},  // gn2_02 gn2_04
    {197, "B", 0, true, {{1100, 0, -150}, {-874, 0, -150}}},  // gn2_02 gn2_03
    {198, "D", 0, true, {{-570, 309, -20}, {10, 150, 0}}},  // gn2_02 gn2_06
    {199, "", 2, true, {{75, 100, 0}, {-425, 490, 0}}},  // gn2_02 gn2_05
    {200, "", 0, true, {{335, 9, 0}, {0, 0, 0}}},  // gn2_03 bos_01
    {201, "", 0, true, {{0, 72, 0}, {0, 0, 0}}},  // gn2_05 gn3_01
    {202, "a", 0, true, {{-701, 206, 0}, {-456, 289, -175}}},  // gn2_02 gn2_02
    {203, "", 1, true, {{1125, 80, 0}, {-525, 900, 25}}},  // gn3_01 gn3_03
    {204, "", 1, true, {{-425, 450, -50}, {5046, 1400, -250}}},  // gn3_03 gn3_13
    {205, "A", 0, true, {{250, 150, 25}, {-525, 250, 0}}},  // gn3_03 gn3_10
    {206, "", 2, true, {{750, 50, 25}, {-2674, 0, -2}}},  // gn3_03 gn3_15
    {207, "B", 0, true, {{-246, 0, -250}, {-1749, 350, -150}}},  // gn3_13 gn3_14
    {208, "C", 0, true, {{150, 150, -150}, {-225, 0, -75}}},  // gn3_14 gn3_09
    {209, "F", 0, true, {{-251, 0, -100}, {-4947, 0, -151}}},  // gn3_15 gn3_11
    {210, "D", 0, true, {{-125, 100, 0}, {-425, 0, 25}}},  // gn3_15 gn3_05
    {211, "E", 0, true, {{924, 0, -100}, {-175, 0, -75}}},  // gn3_15 gn3_04
    {212, "G", 0, true, {{2550, 0, -100}, {-4947, 0, -250}}},  // gn3_15 gn3_12
    {213, "", 2, true, {{-613, 650, -2}, {-612, -100, 0}}},  // gn3_15 gn3_16
    {214, "", 2, true, {{1288, -100, 0}, {1285, 650, -2}}},  // gn3_16 gn3_15
    {215, "", 1, true, {{4947, 0, -465}, {-1075, 600, -75}}},  // gn3_11 gn3_06
    {216, "H", 0, true, {{270, 0, -2}, {-120, 0, 0}}},  // gn3_11 gn3_07
    {217, "", 1, true, {{4947, 0, -250}, {-972, 475, -75}}},  // gn3_12 gn3_08
    {218, "", 2, true, {{63, 50, -2}, {-565, 800, -2}}},  // gn4_01 gn4_02
    {219, "A", 0, true, {{355, 10, 0}, {-203, 0, 0}}},  // gn4_01 gn4_17
    {220, "", 1, true, {{1527, 225, -75}, {-175, 0, -75}}},  // gn4_01 gn4_14
    {221, "", 1, true, {{-1120, 575, -75}, {175, 0, -75}}},  // gn4_02 gn4_10
    {222, "", 1, true, {{323, 375, -75}, {-120, 0, -75}}},  // gn4_02 gn4_03
    {223, "B", 0, true, {{216, 375, -75}, {0, 0, -75}}},  // gn4_02 gn4_03
    {224, "", 2, false, {{125, 40, -2}, {0, 90, 0}}},  // gn4_02 gn4_04
    {225, "", 1, true, {{198, 0, -75}, {-198, 0, -75}}},  // gn4_04 gn4_05
    {226, "", 1, true, {{198, 0, -75}, {-198, 0, -75}}},  // gn4_05 gn4_06
    {227, "", 2, true, {{-200, 50, 0}, {-175, 0, 0}}},  // gn4_04 gn4_07
    {228, "", 2, true, {{0, 50, 0}, {0, 90, 0}}},  // gn4_05 gn4_08
    {229, "", 2, true, {{200, 50, 0}, {175, 0, 0}}},  // gn4_06 gn4_09
    {230, "", 1, true, {{196, 0, -75}, {-198, 0, -75}}},  // gn4_07 gn4_08
    {231, "", 1, true, {{197, 0, -75}, {-198, 0, -75}}},  // gn4_08 gn4_09
    {232, "C", 0, true, {{-125, 0, -75}, {195, 0, -75}}},  // gn4_10 gn4_11
    {233, "", 2, true, {{-300, 30, 0}, {-50, 350, 0}}},  // gn4_11 gn4_12
    {234, "", 1, true, {{510, 125, -3}, {-220, 50, -5}}},  // gn4_12 gn4_13
    {235, "D", 0, true, {{325, 181, 0}, {175, 50, 0}}},  // gn4_11 gn4_13
    {236, "", 0, true, {{0, 16, -5}, {0, 0, 0}}},  // gn4_13 bos_01
    {237, "", 1, true, {{225, 0, -75}, {-950, 350, -125}}},  // gn4_14 gn4_15
    {238, "E", 0, true, {{76, 350, -125}, {-205, 0, -200}}},  // gn4_15 gn4_16
    {239, "", 0, true, {{0, 15, 0}, {0, 0, 0}}},  // gn4_16 ls4_11
    {240, "", 0, true, {{198, 15, 0}, {0, 0, 0}}},  // gn4_16 mac_02
    {0, "A", 0, true, {{1126, 100, -330}, {125, 0, -100}}},  // he1_01 he1_06
    {1, "", 2, true, {{475, 30, 0}, {150, 0, 0}}},  // he1_01 he1_03
    {2, "", 2, true, {{150, 0, 0}, {475, 30, 0}}},  // he1_03 he1_01
    {3, "", 2, true, {{101, 0, -150}, {-2750, 0, -150}}},  // he1_01 he1_02
    {4, "", 1, true, {{1450, 0, -150}, {-2750, 0, -150}}},  // he1_02 he1_04
    {5, "B", 0, true, {{1000, 150, -150}, {-2800, 0, -150}}},  // he1_04 he1_05
    {6, "", 0, true, {{2224, 90, 0}, {0, 0, 0}}},  // he1_05 he2_01
    {7, "", 1, true, {{1600, 900, -150}, {-650, 0, -150}}},  // he2_01 he2_02
    {8, "A", 0, true, {{1500, 0, -150}, {400, 100, -150}}},  // he2_01 he2_02
    {9, "", 1, true, {{3351, 1300, -150}, {-2050, 0, -150}}},  // he2_02 he2_03
    {10, "", 2, true, {{-1617, 39, -194}, {106, 0, 48}}},  // he2_03 he2_04
    {11, "", 2, true, {{513, 84, -194}, {-101, 0, 52}}},  // he2_03 he2_05
    {12, "B", 0, true, {{-250, 80, -125}, {-75, 0, 0}}},  // he2_03 he2_08
    {13, "", 2, true, {{-75, 80, -178}, {-425, 0, 2}}},  // he2_03 he2_06
    {14, "", 1, true, {{400, 0, -95}, {-70, 0, -100}}},  // he2_06 he2_09
    {15, "C", 0, true, {{70, 0, -100}, {0, 0, -100}}},  // he2_09 he2_07
    {16, "a", 0, true, {{-1375, 30, 0}, {-1423, 73, -165}}},  // he2_03 he2_03
    {17, "b", 0, true, {{627, 30, 0}, {310, 78, -165}}},  // he2_03 he2_03
    {18, "", 1, true, {{2250, 0, -250}, {-1750, 0, -250}}},  // he3_01 he3_02
    {19, "", 2, true, {{0, -50, 0}, {0, 600, 1300}}},  // he3_02 he3_02/path
    {20, "", 2, false, {{0, 0, -250}, {-1850, 0, -250}}},  // he3_01 he3_03
    {21, "", 1, true, {{1824, 0, -250}, {0, 0, -250}}},  // he3_03 he3_04
    {22, "A", 0, true, {{1526, 275, 0}, {-175, 100, -25}}},  // he3_03 he3_05
    {23, "", 2, true, {{500, 0, -250}, {1, 0, -250}}},  // he3_04 he3_06
    {24, "", 1, true, {{-799, 250, -250}, {650, 0, -250}}},  // he3_06 he3_07
    {25, "", 2, true, {{399, 200, -250}, {-750, 0, -250}}},  // he3_06 he3_08
    {26, "", 0, true, {{1625, 104, 0}, {0, 0, 0}}},  // he3_08 he4_01
    {27, "", 1, true, {{550, 0, -100}, {-750, 0, -150}}},  // he4_01 he4_02
    {28, "A", 0, true, {{374, 0, -150}, {-650, 25, -75}}},  // he4_02 he4_03
    {29, "", 1, true, {{688, 75, -75}, {-275, 50, -76}}},  // he4_03 he4_04
    {30, "B", 0, true, {{300, 0, -75}, {-650, 50, -150}}},  // he4_03 he4_05
    {31, "", 2, true, {{645, 175, -150}, {-150, 250, -100}}},  // he4_05 he4_06
    {32, "", 1, true, {{645, 50, -150}, {-275, 200, -76}}},  // he4_05 he4_12
    {33, "C", 0, true, {{100, 125, -75}, {-12, 0, -100}}},  // he4_12 he4_07
    {34, "D", 0, true, {{188, 0, -100}, {175, -950, -150}}},  // he4_07 he4_08
    {35, "E", 0, true, {{175, -350, -150}, {-500, 0, -250}}},  // he4_08 he4_09
    {36, "", 2, true, {{575, 500, 0}, {-500, 30, -92}}},  // he4_09 he4_10
    {37, "F", 0, false, {{498, 0, -250}, {-500, 150, -150}}},  // he4_10 he4_11
    {399, "", 1, true, {{997, 0, 0}, {-750, 0, -200}}},  // ls1_01 ls1_02
    {400, "", 1, true, {{900, 0, -200}, {-1150, 0, -150}}},  // ls1_02 ls1_03
    {401, "A", 0, true, {{-1, 350, -150}, {750, 150, -125}}},  // ls1_03 ls1_04
    {402, "", 1, true, {{1150, 700, -150}, {-500, 0, -150}}},  // ls1_03 ls1_05
    {403, "", 2, true, {{25, 200, -150}, {100, 0, -143}}},  // ls1_05 ls1_06
    {404, "C", 0, true, {{875, 230, 0}, {-1175, 0, -2}}},  // ls1_06 ls1_07
    {405, "B", 0, true, {{550, 0, -150}, {-1900, 0, -150}}},  // ls1_05 ls1_08
    {406, "", 1, true, {{1900, 0, -150}, {-1150, 0, -150}}},  // ls1_08 ls1_09
    {407, "", 1, true, {{1150, 700, -150}, {-1100, 0, -350}}},  // ls1_09 ls1_10
    {408, "", 1, true, {{1250, 999, 0}, {-250, 0, -150}}},  // ls1_10 ls1_11
    {409, "", 1, true, {{300, 0, -150}, {-400, 0, -150}}},  // ls1_11 ls1_12
    {410, "", 0, true, {{320, 15, 0}, {0, 0, 0}}},  // ls1_12 ls2_01
    {411, "", 1, true, {{1900, 0, -150}, {-200, 0, -150}}},  // ls2_01 ls2_02
    {412, "", 2, true, {{0, 0, -100}, {153, 150, -105}}},  // ls2_02 ls2_03
    {413, "A", 0, true, {{58, 0, -105}, {-200, 305, -100}}},  // ls2_03 ls2_02
    {414, "B", 0, true, {{58, 0, -105}, {-100, 100, 0}}},  // ls2_03 ls2_06
    {415, "B", 0, true, {{58, 0, -105}, {0, 50, 0}}},  // ls2_03 ls2_06
    {416, "B", 0, true, {{58, 0, -105}, {100, 75, 0}}},  // ls2_03 ls2_06
    {417, "B", 0, true, {{58, 0, -105}, {200, 125, 0}}},  // ls2_03 ls2_06
    {418, "", 1, false, {{375, 0, -5}, {500, 0, -100}}},  // ls2_03 ls2_04
    {419, "", 1, false, {{-375, 0, -5}, {-550, 0, -100}}},  // ls2_03 ls2_05
    {420, "", 1, true, {{200, 0, -150}, {-1150, 0, -150}}},  // ls2_02 ls2_07
    {421, "C", 0, true, {{0, 350, -150}, {-1100, 0, -175}}},  // ls2_07 ls2_08
    {422, "", 1, true, {{1150, 700, -150}, {-900, 0, -150}}},  // ls2_07 ls2_09
    {423, "", 2, true, {{-500, 0, 0}, {-60, 150, 0}}},  // ls2_09 ls2_10
    {424, "F", 0, true, {{-175, 0, 0}, {-675, 30, 0}}},  // ls2_10 ls2_09
    {425, "D", 0, true, {{1, 0, 0}, {-60, 150, 0}}},  // ls2_09 ls2_11
    {426, "G", 0, true, {{-175, 0, 0}, {-175, 30, 0}}},  // ls2_11 ls2_09
    {427, "", 2, true, {{500, 0, 0}, {-60, 150, 0}}},  // ls2_09 ls2_12
    {428, "H", 0, true, {{-175, 0, 0}, {325, 30, 0}}},  // ls2_12 ls2_09
    {429, "E", 0, true, {{900, 0, -150}, {-200, 0, -150}}},  // ls2_09 ls2_13
    {430, "", 1, true, {{200, 0, -150}, {-400, 0, -150}}},  // ls2_13 ls2_14
    {431, "", 1, true, {{425, 0, -150}, {-400, 0, -150}}},  // ls2_14 ls2_15
    {432, "", 1, true, {{425, 0, -150}, {-400, 0, -150}}},  // ls2_15 ls2_16
    {433, "", 1, true, {{425, 0, -150}, {-200, 0, -150}}},  // ls2_16 ls2_17
    {434, "", 1, true, {{250, 0, -150}, {-400, 0, -150}}},  // ls2_17 ls2_18
    {435, "", 0, true, {{360, 23, 0}, {0, 0, 0}}},  // ls2_18 ls3_01
    {436, "", 0, true, {{-1801, 15, 0}, {0, 0, 0}}},  // ls2_01 mac_02
    {437, "", 1, true, {{1900, 0, -150}, {-650, 0, -150}}},  // ls3_01 ls3_02
    {438, "", 1, true, {{750, 50, 0}, {-1150, 0, -150}}},  // ls3_02 ls3_03
    {439, "A", 0, true, {{1150, 0, -150}, {-1150, 0, -150}}},  // ls3_03 ls3_04
    {440, "", 1, true, {{1150, 0, -150}, {-250, 0, -125}}},  // ls3_04 ls3_05
    {441, "", 1, false, {{300, 0, -125}, {-250, 0, -125}}},  // ls3_05 ls3_06
    {442, "", 1, false, {{150, 0, -125}, {-250, 0, -125}}},  // ls3_06 ls3_07
    {443, "B", 0, true, {{300, 0, -125}, {-250, 0, -125}}},  // ls3_07 ls3_08
    {444, "", 1, false, {{300, 0, -125}, {-250, 0, -125}}},  // ls3_07 ls3_09
    {445, "", 1, true, {{1150, 700, -150}, {-650, 0, -150}}},  // ls3_04 ls3_10
    {446, "", 1, true, {{750, 60, 0}, {-1150, 0, -150}}},  // ls3_10 ls3_11
    {447, "", 1, true, {{1150, 0, -150}, {-400, 0, -150}}},  // ls3_11 ls3_12
    {448, "", 1, true, {{400, 0, -150}, {-400, 0, -150}}},  // ls3_12 ls3_13
    {449, "", 0, true, {{30, 75, 0}, {0, 0, 0}}},  // ls3_12 he1_02
    {450, "", 0, true, {{360, 22, 0}, {0, 0, 0}}},  // ls3_13 ls4_01
    {451, "", 1, true, {{1900, 0, -150}, {-275, 0, -150}}},  // ls4_01 ls4_13
    {452, "", 1, true, {{275, 0, -150}, {-1150, 100, -200}}},  // ls4_13 ls4_03
    {453, "", 1, true, {{1150, 550, -200}, {-1150, 100, -150}}},  // ls4_03 ls4_04
    {454, "A", 0, true, {{0, 280, -75}, {-675, 0, 0}}},  // ls4_04 ls4_05
    {455, "B", 0, true, {{1150, 550, -150}, {-1900, 0, -150}}},  // ls4_04 ls4_06
    {456, "", 1, true, {{1900, 0, -150}, {-1000, 0, -73}}},  // ls4_06 ls4_07
    {457, "", 1, true, {{999, 0, 779}, {-1000, 0, 780}}},  // ls4_07 ls4_08
    {458, "", 1, true, {{1000, 0, -73}, {-1000, 0, -73}}},  // ls4_08 ls4_09
    {459, "C", 0, true, {{1000, 0, 1090}, {-1150, 0, -150}}},  // ls4_09 ls4_10
    {460, "", 1, true, {{1150, 700, -150}, {-650, 0, -200}}},  // ls4_10 ls4_11
    {461, "D", 0, true, {{0, 0, -200}, {-950, 0, -200}}},  // ls4_11 ls4_12
    {38, "", 1, true, {{400, 0, -150}, {-890, 0, -150}}},  // mi1_01 mi1_08
    {39, "A", 0, true, {{400, 230, 0}, {-125, 0, 0}}},  // mi1_01 mi1_05
    {40, "", 2, true, {{-250, 0, -150}, {-125, 0, -150}}},  // mi1_08 mi1_09
    {41, "", 1, false, {{400, 0, -150}, {-1149, 0, -150}}},  // mi1_08 mi1_11
    {42, "B", 0, true, {{2124, 0, -150}, {-1150, 0, -150}}},  // mi1_11 mi1_10
    {43, "C", 0, true, {{225, 30, 0}, {125, 0, 0}}},  // mi1_10 mi1_06
    {44, "", 2, false, {{-150, 30, 0}, {-125, 0, -5}}},  // mi1_06 mi1_07
    {45, "H", 0, false, {{500, 200, -150}, {-400, 500, -150}}},  // mi1_10 mi1_04
    {46, "F", 0, true, {{650, 200, -150}, {100, 325, -100}}},  // mi1_10 mi1_02
    {47, "D", 0, true, {{800, 200, -150}, {100, 325, -100}}},  // mi1_10 mi1_03
    {48, "E", 0, true, {{950, 200, -150}, {-100, 0, -100}}},  // mi1_10 mi1_03
    {49, "G", 0, true, {{1100, 200, -150}, {-100, 0, -100}}},  // mi1_10 mi1_02
    {50, "", 0, true, {{350, 323, 0}, {0, 0, 0}}},  // mi1_04 mi2_01
    {51, "a", 0, true, {{-900, 230, 0}, {-806, 104, -162}}},  // mi1_08 mi1_08
    {52, "A", 0, true, {{0, 50, -150}, {-600, 0, -105}}},  // mi2_01 mi2_02
    {53, "", 1, true, {{750, 0, 2}, {-450, 0, -150}}},  // mi2_02 mi2_03
    {54, "B", 0, true, {{125, 200, -150}, {-303, 0, -150}}},  // mi2_03 mi2_04
    {55, "C", 0, true, {{325, 200, -150}, {-500, 0, -150}}},  // mi2_03 mi2_05
    {56, "D", 0, true, {{525, 200, -150}, {-625, 0, -150}}},  // mi2_03 mi2_06
    {57, "E", 0, true, {{125, 0, -150}, {-625, 0, -150}}},  // mi2_03 mi2_07
    {58, "", 1, true, {{525, 0, -150}, {-275, 0, -150}}},  // mi2_03 mi2_08
    {59, "", 2, true, {{50, -150, 0}, {-60, 100, 0}}},  // mi2_04 mi2_09
    {60, "", 2, true, {{325, 62, 0}, {-60, 100, 0}}},  // mi2_05 mi2_10
    {61, "", 2, true, {{-76, -150, 0}, {-60, 100, 0}}},  // mi2_07 mi2_11
    {62, "", 2, true, {{-175, -50, 0}, {-100, 30, 0}}},  // mi2_09 mi2_04
    {63, "", 2, true, {{-175, -50, 0}, {175, 180, 0}}},  // mi2_10 mi2_05
    {64, "", 2, true, {{-175, -50, 0}, {-225, 30, 0}}},  // mi2_11 mi2_07
    {65, "", 0, true, {{252, 22, 0}, {0, 0, 0}}},  // mi2_08 mi3_01
    {66, "E", 0, true, {{400, 0, -150}, {-150, 0, -150}}},  // mi3_01 mi3_06
    {67, "A", 0, true, {{-400, 200, -150}, {-150, 0, -150}}},  // mi3_01 mi3_05
    {68, "B", 0, true, {{-400, 400, -150}, {-150, 0, -150}}},  // mi3_01 mi3_02
    {69, "C", 0, true, {{-100, 400, -150}, {-400, 0, -150}}},  // mi3_01 mi3_03
    {70, "D", 0, true, {{200, 400, -150}, {-400, 0, -150}}},  // mi3_01 mi3_04
    {71, "", 2, true, {{150, 0, -100}, {-175, 0, -100}}},  // mi4_01 mi4_02
    {72, "", 1, true, {{400, 0, -100}, {-175, 0, -100}}},  // mi4_01 mi4_03
    {73, "G", 0, true, {{175, 0, -100}, {0, 100, -100}}},  // mi4_02 mi4_04
    {74, "H", 0, true, {{175, 0, -100}, {225, 0, -100}}},  // mi4_03 mi4_04
    {75, "", 1, true, {{175, 170, -100}, {-225, 175, -100}}},  // mi4_03 mi4_05
    {76, "J", 0, true, {{-225, 150, -100}, {75, 0, -100}}},  // mi4_04 mi4_06
    {77, "K", 0, true, {{225, 175, -100}, {275, 0, -100}}},  // mi4_05 mi4_06
    {78, "", 1, true, {{275, 250, -100}, {-325, 350, -100}}},  // mi4_06 mi4_09
    {79, "", 1, true, {{275, 0, -100}, {-225, 0, -100}}},  // mi4_09 mi4_07
    {80, "", 2, true, {{-225, 175, -100}, {-225, 0, -100}}},  // mi4_07 mi4_08
    {81, "L", 0, true, {{225, 175, -100}, {225, 0, -100}}},  // mi4_07 mi4_10
    {82, "", 1, true, {{225, 0, -100}, {-225, 0, -100}}},  // mi4_08 mi4_10
    {83, "M", 0, true, {{-225, 175, -100}, {-225, 175, -100}}},  // mi4_08 mi4_10
    {84, "N", 0, true, {{250, 175, -248}, {225, 175, -100}}},  // mi4_08 mi4_11
    {85, "", 1, true, {{225, 175, -100}, {-225, 0, -100}}},  // mi4_10 mi4_11
    {86, "P", 0, true, {{225, 0, -100}, {275, 650, -100}}},  // mi4_11 mi4_09
    {87, "", 2, true, {{-225, 175, -100}, {-225, 0, -100}}},  // mi4_11 mi4_15
    {88, "", 1, true, {{225, 175, -100}, {-275, 0, -100}}},  // mi4_15 mi4_12
    {89, "", 2, true, {{-45, 0, -100}, {181, 0, -105}}},  // mi4_12 mi4_13
    {90, "Q", 0, true, {{95, 0, -100}, {173, 0, -105}}},  // mi4_12 mi4_14
    {137, "", 0, true, {{-350, 1020, 0}, {0, 0, 0}}},  // sp1_01 mac_02
    {138, "", 1, true, {{458, 278, 0}, {-1900, 150, 0}}},  // sp1_01 sp1_02
    {139, "", 1, true, {{1801, 150, 0}, {-850, 150, 0}}},  // sp1_02 sp1_03
    {140, "", 1, true, {{710, 200, 0}, {-550, 100, 0}}},  // sp1_03 sp1_04
    {141, "A", 0, true, {{850, 50, 0}, {-251, 200, 0}}},  // sp1_03 sp1_04
    {142, "B", 0, true, {{450, 200, 0}, {150, 150, 0}}},  // sp1_04 sp1_05
    {143, "C", 0, true, {{-876, 100, 0}, {-1648, 212, -5}}},  // sp1_05 sp1_06
    {144, "", 2, true, {{-231, 157, -202}, {0, 200, 0}}},  // sp1_06 sp1_07
    {145, "", 0, true, {{1599, 79, -5}, {0, 0, 0}}},  // sp1_06 sp2_01
    {146, "a", 0, true, {{0, 69, -5}, {-150, 118, -5}}},  // sp1_06 sp1_06
    {147, "", 1, true, {{1625, 550, -152}, {-1601, 0, -150}}},  // sp2_01 sp2_03
    {148, "B", 0, true, {{1775, 450, -150}, {-651, 200, -150}}},  // sp2_03 sp2_10
    {149, "", 1, true, {{3651, 200, -150}, {-650, 200, -150}}},  // sp2_10 sp2_05
    {150, "", 1, true, {{675, 275, -150}, {-75, 0, -122}}},  // sp2_05 sp2_08
    {151, "A", 0, true, {{-100, 125, -150}, {-400, 0, -150}}},  // sp2_01 sp2_02
    {152, "C", 0, true, {{-350, 600, -150}, {-75, 0, -122}}},  // sp2_03 sp2_06
    {153, "D", 0, true, {{550, 300, -150}, {-550, 50, -150}}},  // sp2_03 sp2_04
    {154, "", 1, true, {{550, 300, -150}, {-75, 0, -122}}},  // sp2_04 sp2_07
    {155, "", 2, true, {{274, 1250, -3}, {0, 30, -2}}},  // sp2_03 sp2_09
    {156, "", 0, true, {{349, 7, 0}, {0, 0, 0}}},  // sp2_02 sp3_01
    {157, "", 1, true, {{1800, 55, -150}, {-649, 60, -150}}},  // sp3_01 sp3_02
    {158, "", 2, true, {{0, 60, -150}, {-180, 60, -150}}},  // sp3_02 sp3_03
    {159, "A", 0, true, {{550, 133, -36}, {-225, 474, 0}}},  // sp3_02 sp3_04
    {160, "", 1, true, {{550, 1375, 0}, {-350, 148, -75}}},  // sp3_04 sp3_05
    {161, "B", 0, true, {{26, 775, 0}, {-800, 150, 0}}},  // sp3_04 sp3_06
    {162, "C", 0, true, {{574, 225, 0}, {500, 150, 0}}},  // sp3_04 sp3_06
    {163, "D", 0, true, {{-550, 150, 0}, {0, 140, 0}}},  // sp3_04 sp3_07
    {164, "", 0, true, {{300, 44, -36}, {0, 0, 0}}},  // sp3_03 sp4_01
    {165, "", 1, true, {{400, 0, -148}, {-400, 0, -148}}},  // sp4_01 sp4_02
    {166, "", 1, true, {{400, 0, -148}, {-400, 0, -147}}},  // sp4_02 sp4_03
    {167, "", 2, true, {{447, 175, 0}, {447, 200, 0}}},  // sp4_02 sp4_04
    {168, "", 1, true, {{-350, 200, -150}, {150, 0, -100}}},  // sp4_04 sp4_05
    {169, "A", 0, true, {{400, 415, -147}, {-57, 125, -147}}},  // sp4_03 sp4_06
    {170, "", 1, true, {{107, 50, -147}, {-250, 0, -148}}},  // sp4_06 sp4_07
    {171, "B", 0, true, {{-57, 1400, -147}, {-150, 250, -100}}},  // sp4_06 sp4_08
    {172, "C", 0, true, {{250, 15, -100}, {-350, 365, -150}}},  // sp4_08 sp4_04
    {173, "D", 0, true, {{447, 365, 0}, {-251, 115, 75}}},  // sp4_04 sp4_07
    {174, "", 2, true, {{25, 74, -95}, {-175, 250, 0}}},  // sp4_07 sp4_15
    {175, "", 1, true, {{300, 0, -148}, {-450, 0, -105}}},  // sp4_07 sp4_16
    {176, "", 1, true, {{449, 0, -105}, {-350, 0, -148}}},  // sp4_16 sp4_10
    {177, "", 1, true, {{457, 250, -148}, {-408, 500, -150}}},  // sp4_10 sp4_12
    {178, "", 2, true, {{-200, 915, -148}, {150, 115, -100}}},  // sp4_10 sp4_11
    {179, "E", 0, true, {{-150, 0, -100}, {-350, 0, -148}}},  // sp4_11 sp4_13
    {180, "", 1, false, {{350, 0, -148}, {-150, 0, -100}}},  // sp4_13 sp4_14
    {181, "F", 0, true, {{-1, 150, 1}, {0, 0, 0}}},  // sp4_13 sp4_17
    {182, "a", 0, true, {{-400, 300, -147}, {-250, 415, -147}}},  // sp4_03 sp4_03
    {183, "b", 0, true, {{-258, 1050, -147}, {107, 1050, -147}}},  // sp4_06 sp4_06
    {184, "c", 0, true, {{-408, 100, -150}, {-300, 0, -150}}},  // sp4_12 sp4_12
    {185, "d", 0, true, {{200, 0, -150}, {200, 215, -150}}},  // sp4_12 sp4_12
    {91, "", 2, false, {{-250, 550, -149}, {-1200, 0, -149}}},  // ta1_01 ta1_02
    {92, "B", 0, true, {{2100, 0, -149}, {-526, 100, -150}}},  // ta1_02 ta1_09
    {93, "", 2, true, {{249, -130, 0}, {-1839, 775, 0}}},  // ta1_01 ta1_03
    {94, "D", 0, true, {{1625, 75, 0}, {250, 300, 0}}},  // ta1_03 ta1_01
    {95, "E", 0, true, {{1725, 75, 0}, {1098, 100, 0}}},  // ta1_03 ta1_04
    {96, "F", 0, true, {{1250, 75, 0}, {-726, 100, 0}}},  // ta1_03 ta1_04
    {97, "", 2, true, {{-375, 75, 0}, {125, 0, 0}}},  // ta1_03 ta1_06
    {98, "H", 0, true, {{125, 0, 0}, {-76, 50, 0}}},  // ta1_06 ta1_03
    {99, "G", 0, true, {{450, 100, 0}, {-175, 0, 0}}},  // ta1_03 ta1_08
    {100, "", 2, true, {{1825, 75, 0}, {0, 300, 0}}},  // ta1_03 ta1_07
    {101, "A", 0, true, {{1289, 49, -164}, {200, 200, 0}}},  // ta1_01 ta1_05
    {102, "C", 0, false, {{-175, -1, 0}, {1193, 100, -164}}},  // ta1_05 ta1_01
    {103, "", 0, true, {{4398, 28, 0}, {0, 0, 0}}},  // ta1_04 ta2_01
    {104, "a", 0, true, {{1675, 100, 0}, {1608, 50, -164}}},  // ta1_01 ta1_01
    {105, "b", 0, true, {{-2176, 150, 0}, {-2116, 91, -164}}},  // ta1_02 ta1_02
    {106, "", 2, true, {{2150, 150, 0}, {-1000, 250, 0}}},  // ta2_01 ta2_02
    {107, "", 2, true, {{125, 383, 0}, {-1000, 697, 0}}},  // ta2_02 ta2_03
    {108, "", 1, true, {{750, 50, -75}, {-175, 0, -150}}},  // ta2_03 ta2_04
    {109, "A", 0, false, {{1749, 0, -145}, {-1651, 0, -150}}},  // ta2_01 ta2_05
    {110, "", 1, true, {{1174, 50, 0}, {-175, 50, 0}}},  // ta2_05 ta2_06
    {111, "", 1, true, {{450, 2058, 0}, {-145, 75, 0}}},  // ta3_01 ta3_05
    {112, "A", 0, true, {{0, 2400, -150}, {0, 0, -245}}},  // ta3_01 ta3_02
    {113, "B", 0, true, {{-175, 246, -5}, {-175, 2320, 0}}},  // ta3_02 ta3_02/top
    {114, "", 1, true, {{200, 1220, 0}, {-470, 25, 0}}},  // ta3_02 ta3_06
    {115, "", 1, true, {{215, 1700, 0}, {-170, 0, 0}}},  // ta3_02 ta3_07
    {116, "", 1, true, {{-175, 1970, 0}, {345, 156, 0}}},  // ta3_02 ta3_08
    {117, "C", 0, false, {{0, 2325, -245}, {51, 100, -150}}},  // ta3_02/top ta3_03
    {118, "D", 0, true, {{1600, 1025, 0}, {-225, 0, -6}}},  // ta3_03 ta3_04
    {119, "", 0, true, {{200, 94, -6}, {0, 0, 0}}},  // ta3_04 ta4_01
    {120, "", 2, true, {{475, 30, 0}, {-100, 0, 0}}},  // ta4_01 ta4_02
    {121, "", 1, true, {{250, 0, -150}, {-175, 0, -95}}},  // ta4_01 ta4_03
    {122, "", 1, true, {{174, 0, -95}, {-675, 0, -145}}},  // ta4_03 ta4_04
    {123, "A", 0, true, {{175, 30, -150}, {-650, 75, -150}}},  // ta4_03 ta4_12
    {124, "", 1, true, {{675, 0, -145}, {-175, 0, -145}}},  // ta4_04 ta4_05
    {125, "B", 0, true, {{4, 0, -145}, {-238, 0, -145}}},  // ta4_04 ta4_13
    {126, "", 1, true, {{-175, 350, -145}, {683, 0, -145}}},  // ta4_05 ta4_06
    {127, "", 1, true, {{-675, 0, -145}, {175, 0, -145}}},  // ta4_06 ta4_07
    {128, "C", 0, true, {{0, 0, -145}, {-300, 100, -100}}},  // ta4_06 ta4_14
    {129, "", 1, true, {{175, 350, -145}, {-950, 0, -95}}},  // ta4_07 ta4_08
    {130, "", 1, true, {{950, 0, -95}, {-175, 0, -95}}},  // ta4_08 ta4_09
    {131, "", 1, true, {{74, 0, -95}, {-147, 0, -145}}},  // ta4_09 ta4_10
    {132, "", 1, true, {{500, 100, -100}, {-225, 0, -95}}},  // ta4_14 ta4_11
    {133, "", 2, true, {{25, 200, -54}, {25, 899, 50}}},  // ta4_11 ta4_11/up
    {134, "D", 0, true, {{150, 0, 2}, {0, 100, 0}}},  // ta4_09 ta4_15
    {135, "D", 0, true, {{100, 0, -54}, {0, 100, 0}}},  // ta4_11 ta4_15
    {136, "E", 0, true, {{-175, -50, 0}, {-225, 50, 0}}},  // ta4_15 ta4_12
    {241, "", 1, true, {{500, 0, -150}, {-650, 0, -200}}},  // wa1_01 wa1_02
    {242, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_02 wa1_03
    {243, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_03 wa1_04
    {244, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_04 wa1_05
    {245, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_05 wa1_06
    {246, "B", 0, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_06 wa1_07
    {247, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_07 wa1_08
    {248, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_08 wa1_09
    {249, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_09 wa1_10
    {250, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_10 wa1_11
    {251, "C", 0, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_11 wa1_12
    {252, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_12 wa1_13
    {253, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_13 wa1_14
    {254, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_14 wa1_15
    {255, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_15 wa1_16
    {256, "D", 0, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_16 wa1_17
    {257, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_17 wa1_18
    {258, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_18 wa1_19
    {259, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_19 wa1_20
    {260, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_20 wa1_21
    {261, "E", 0, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_21 wa1_22
    {262, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_22 wa1_23
    {263, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_23 wa1_24
    {264, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_24 wa1_25
    {265, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa1_25 wa1_26
    {266, "", 0, true, {{625, 15, 0}, {0, 0, 0}}},  // wa1_26 wa2_01
    {269, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_01 wa2_02
    {270, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_02 wa2_03
    {271, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_03 wa2_04
    {272, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_04 wa2_05
    {273, "A", 0, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_05 wa2_06
    {274, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_06 wa2_07
    {275, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_07 wa2_08
    {276, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_08 wa2_09
    {277, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_09 wa2_10
    {278, "B", 0, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_10 wa2_11
    {279, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_11 wa2_12
    {280, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_12 wa2_13
    {281, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_13 wa2_14
    {282, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_14 wa2_15
    {283, "C", 0, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_15 wa2_16
    {284, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_16 wa2_17
    {285, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_17 wa2_18
    {286, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_18 wa2_19
    {287, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_19 wa2_20
    {288, "D", 0, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_20 wa2_21
    {289, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_21 wa2_22
    {290, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_22 wa2_23
    {291, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_23 wa2_24
    {292, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa2_24 wa2_25
    {293, "", 0, true, {{0, 15, 0}, {0, 0, 0}}},  // wa2_06 mac_02
    {294, "", 0, true, {{624, 15, 0}, {0, 0, 0}}},  // wa2_25 wa3_01
    {295, "", 1, true, {{649, 0, -200}, {-651, 0, -200}}},  // wa3_01 wa3_02
    {296, "", 1, true, {{649, 0, -200}, {-651, 0, -200}}},  // wa3_02 wa3_03
    {297, "", 1, true, {{649, 0, -200}, {-651, 0, -200}}},  // wa3_03 wa3_04
    {298, "", 1, true, {{651, 0, -200}, {-651, 0, -200}}},  // wa3_04 wa3_05
    {299, "A", 0, true, {{649, 0, -200}, {-651, 0, -200}}},  // wa3_05 wa3_06
    {300, "", 1, true, {{649, 0, -200}, {-651, 0, -200}}},  // wa3_06 wa3_07
    {301, "", 1, true, {{649, 0, -200}, {-651, 0, -200}}},  // wa3_07 wa3_08
    {302, "", 1, true, {{649, 0, -200}, {-651, 0, -200}}},  // wa3_08 wa3_09
    {303, "", 1, true, {{651, 0, -200}, {-651, 0, -200}}},  // wa3_09 wa3_10
    {304, "B", 0, true, {{649, 0, -200}, {-651, 0, -200}}},  // wa3_10 wa3_11
    {305, "", 1, true, {{649, 0, -200}, {-651, 0, -200}}},  // wa3_11 wa3_12
    {306, "", 1, true, {{649, 0, -200}, {-651, 0, -200}}},  // wa3_12 wa3_13
    {307, "", 1, true, {{649, 0, -200}, {-651, 0, -200}}},  // wa3_13 wa3_14
    {308, "", 1, true, {{651, 0, -200}, {-651, 0, -200}}},  // wa3_14 wa3_15
    {309, "C", 0, true, {{649, 0, -200}, {-651, 0, -200}}},  // wa3_15 wa3_16
    {310, "", 1, true, {{649, 0, -200}, {-651, 0, -200}}},  // wa3_16 wa3_17
    {311, "", 1, true, {{649, 0, -200}, {-651, 0, -200}}},  // wa3_17 wa3_18
    {312, "", 1, true, {{649, 0, -200}, {-651, 0, -200}}},  // wa3_18 wa3_19
    {313, "", 1, true, {{651, 0, -200}, {-651, 0, -200}}},  // wa3_19 wa3_20
    {314, "D", 0, true, {{649, 0, -200}, {-651, 0, -200}}},  // wa3_20 wa3_21
    {315, "", 1, true, {{649, 0, -200}, {-651, 0, -200}}},  // wa3_21 wa3_22
    {316, "", 1, true, {{649, 0, -200}, {-651, 0, -200}}},  // wa3_22 wa3_23
    {317, "", 1, true, {{649, 0, -200}, {-651, 0, -200}}},  // wa3_23 wa3_24
    {318, "", 1, true, {{651, 0, -200}, {-651, 0, -200}}},  // wa3_24 wa3_25
    {319, "", 0, true, {{624, 32, 0}, {0, 0, 0}}},  // wa3_25 wa4_01
    {320, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_01 wa4_02
    {321, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_02 wa4_03
    {322, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_03 wa4_04
    {323, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_04 wa4_05
    {324, "A", 0, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_05 wa4_06
    {325, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_06 wa4_07
    {326, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_07 wa4_08
    {327, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_08 wa4_09
    {328, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_09 wa4_10
    {329, "B", 0, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_10 wa4_11
    {330, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_11 wa4_12
    {331, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_12 wa4_13
    {332, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_13 wa4_14
    {333, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_14 wa4_15
    {334, "C", 0, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_15 wa4_16
    {335, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_16 wa4_17
    {336, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_17 wa4_18
    {337, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_18 wa4_19
    {338, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_19 wa4_20
    {339, "D", 0, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_20 wa4_21
    {340, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_21 wa4_22
    {341, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_22 wa4_23
    {342, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_23 wa4_24
    {343, "", 1, true, {{650, 0, -200}, {-650, 0, -200}}},  // wa4_24 wa4_25
    {344, "", 1, true, {{650, 0, -200}, {-350, 0, -200}}},  // wa4_25 wa4_26
    {345, "", 0, false, {{-260, 5, 0}, {0, 0, 0}}},  // wa4_26 mac_02
};
constexpr MapGoal kMapGoals[] = {
    {0, 292, -1, 305},  // an1_01
    {293, 293, -1, 306},  // an1_02
    {294, 294, -1, 308},  // an1_04
    {295, 295, -1, 307},  // an1_03
    {296, 296, -1, 311},  // an1_07
    {297, 298, -1, 312},  // an1_08
    {299, 300, -1, 308},  // an1_04
    {301, 303, -1, 305},  // an1_01
    {304, 304, -1, 308},  // an1_04
    {305, 306, -1, 309},  // an1_05
    {0, 307, -1, 316},  // an2_01
    {308, 310, -1, 317},  // an2_02
    {311, 311, -1, 318},  // an2_03
    {312, 313, -1, 319},  // an2_04
    {314, 315, -1, 318},  // an2_03
    {316, 318, -1, 320},  // an2_05
    {319, 319, -1, 322},  // an2_07
    {320, 320, -1, 316},  // an2_01
    {321, 321, -1, 322},  // an2_07
    {322, 322, -1, 321},  // an2_06
    {323, 325, -1, 323},  // an2_08
    {326, 327, -1, 324},  // an2_09
    {0, 328, -1, 326},  // an3_01
    {329, 330, -1, 331},  // an3_06
    {331, 332, -1, 340},  // an3_15
    {333, 339, -1, 329},  // an3_04
    {0, 340, -1, 342},  // an4_01
    {341, 343, -1, 345},  // an4_04
    {344, 344, -1, 342},  // an4_01
    {345, 346, -1, 343},  // an4_02
    {347, 347, -1, 344},  // an4_03
    {348, 348, -1, 343},  // an4_02
    {349, 349, -1, 344},  // an4_03
    {350, 350, -1, 350},  // an4_09
    {351, 352, -1, 351},  // an4_10
    {8, 8, -1, 413},  // mac_02/tower
    {127, 127, -1, 412},  // mac_02/out
    {2, 3, -1, 411},  // mac_02
    {4, 7, -1, 409},  // mac_01
    {8, 8, -1, 411},  // mac_02
    {10, 52, -1, 413},  // mac_02/tower
    {57, 59, -1, 411},  // mac_02
    {60, 60, -1, 409},  // mac_01
    {61, 63, -1, 411},  // mac_02
    {64, 64, -1, 418},  // mac_06
    {65, 94, -1, 413},  // mac_02/tower
    {98, 98, -1, 411},  // mac_02
    {99, 99, -1, 419},  // mac_07
    {100, 124, -1, 413},  // mac_02/tower
    {126, 127, -1, 411},  // mac_02
    {128, 129, -1, 413},  // mac_02/tower
    {130, 131, -1, 411},  // mac_02
    {132, 132, -1, 409},  // mac_01
    {133, 133, -1, 415},  // mac_04
    {134, 172, -1, 413},  // mac_02/tower
    {174, 174, -1, 411},  // mac_02
    {175, 176, -1, -1},  // the other town
    {177, 177, -1, 411},  // mac_02
    {178, 219, -1, 413},  // mac_02/tower
    {221, 222, -1, 411},  // mac_02
    {223, 223, -1, -1},  // the other town
    {224, 274, -1, 413},  // mac_02/tower
    {275, 280, -1, 411},  // mac_02
    {281, 285, -1, 413},  // mac_02/tower
    {287, 288, -1, 411},  // mac_02
    {289, 300, -1, 413},  // mac_02/tower
    {301, 301, -1, 411},  // mac_02
    {302, 302, -1, -1},  // the other town
    {303, 352, -1, 413},  // mac_02/tower
    {354, 354, -1, 411},  // mac_02
    {355, 357, -1, -1},  // the other town
    {417, 417, -1, 413},  // mac_02/tower
    {421, 421, -1, 411},  // mac_02
    {422, 423, -1, 413},  // mac_02/tower
    {2, 8, -1, -1},  // the other town
    {10, 52, -1, 426},  // mac_12/tower
    {57, 64, -1, -1},  // the other town
    {65, 94, -1, 426},  // mac_12/tower
    {98, 99, -1, -1},  // the other town
    {100, 124, -1, 426},  // mac_12/tower
    {126, 127, -1, -1},  // the other town
    {128, 129, -1, 426},  // mac_12/tower
    {130, 133, -1, -1},  // the other town
    {134, 172, -1, 426},  // mac_12/tower
    {174, 174, -1, -1},  // the other town
    {175, 175, -1, 424},  // mac_12
    {176, 176, -1, 422},  // mac_11
    {177, 177, -1, -1},  // the other town
    {178, 219, -1, 426},  // mac_12/tower
    {221, 222, -1, -1},  // the other town
    {223, 223, -1, 430},  // mac_16
    {224, 274, -1, 426},  // mac_12/tower
    {275, 280, -1, -1},  // the other town
    {281, 285, -1, 426},  // mac_12/tower
    {287, 288, -1, -1},  // the other town
    {289, 300, -1, 426},  // mac_12/tower
    {301, 301, -1, -1},  // the other town
    {302, 302, -1, 431},  // mac_17
    {303, 352, -1, 426},  // mac_12/tower
    {354, 354, -1, -1},  // the other town
    {355, 357, -1, 424},  // mac_12
    {417, 417, -1, 426},  // mac_12/tower
    {421, 421, -1, -1},  // the other town
    {422, 423, -1, 426},  // mac_12/tower
    {0, 180, -1, 159},  // gn1_01
    {181, 182, -1, 160},  // gn1_02
    {183, 186, -1, 161},  // gn1_03
    {0, 187, -1, 164},  // gn2_01
    {188, 188, -1, 165},  // gn2_02
    {189, 190, -1, 166},  // gn2_03
    {191, 192, -1, 165},  // gn2_02
    {193, 194, -1, 168},  // gn2_05
    {0, 199, -1, 170},  // gn3_01
    {200, 200, -1, 171},  // gn3_03
    {201, 202, -1, 177},  // gn3_09
    {0, 203, -1, 185},  // gn4_01
    {204, 205, -1, 186},  // gn4_02
    {206, 206, -1, 191},  // gn4_07
    {207, 207, -1, 186},  // gn4_02
    {208, 209, -1, 187},  // gn4_03
    {210, 211, -1, 194},  // gn4_10
    {212, 212, -1, 196},  // gn4_12
    {213, 215, -1, 197},  // gn4_13
    {216, 216, -1, 198},  // gn4_14
    {217, 217, -1, 199},  // gn4_15
    {218, 219, -1, 200},  // gn4_16
    {0, 13, -1, 0},  // he1_01
    {14, 14, -1, 5},  // he1_06
    {15, 15, -1, 0},  // he1_01
    {16, 17, -1, 4},  // he1_05
    {0, 19, -1, 6},  // he2_01
    {20, 21, -1, 9},  // he2_04
    {22, 22, -1, 12},  // he2_07
    {23, 23, -1, 14},  // he2_09
    {24, 24, -1, 12},  // he2_07
    {25, 25, -1, 8},  // he2_03
    {26, 26, -1, 10},  // he2_05
    {27, 28, -1, 8},  // he2_03
    {0, 30, -1, 15},  // he3_01
    {31, 31, -1, 18},  // he3_03
    {32, 33, -1, 19},  // he3_04
    {34, 37, -1, 23},  // he3_08
    {0, 38, -1, 24},  // he4_01
    {39, 39, -1, 27},  // he4_04
    {40, 40, -1, 26},  // he4_03
    {41, 41, -1, 29},  // he4_06
    {42, 43, -1, 28},  // he4_05
    {44, 44, -1, 35},  // he4_12
    {45, 46, -1, 30},  // he4_07
    {47, 48, -1, 31},  // he4_08
    {49, 49, -1, 32},  // he4_09
    {50, 50, -1, 33},  // he4_10
    {51, 52, -1, 34},  // he4_11
    {0, 54, -1, 359},  // ls1_06
    {55, 55, -1, 358},  // ls1_05
    {56, 56, -1, 357},  // ls1_04
    {57, 359, -1, 354},  // ls1_01
    {360, 360, -1, 360},  // ls1_07
    {361, 361, -1, 358},  // ls1_05
    {362, 362, -1, 363},  // ls1_10
    {363, 363, -1, 364},  // ls1_11
    {364, 370, -1, 365},  // ls1_12
    {0, 96, -1, 373},  // ls2_08
    {97, 371, -1, 366},  // ls2_01
    {372, 372, -1, 367},  // ls2_02
    {373, 373, -1, 368},  // ls2_03
    {374, 375, -1, 367},  // ls2_02
    {376, 376, -1, 377},  // ls2_12
    {377, 377, -1, 374},  // ls2_09
    {378, 378, -1, 378},  // ls2_13
    {379, 379, -1, 381},  // ls2_16
    {380, 380, -1, 382},  // ls2_17
    {381, 382, -1, 383},  // ls2_18
    {383, 383, -1, 382},  // ls2_17
    {384, 386, -1, 383},  // ls2_18
    {0, 387, -1, 384},  // ls3_01
    {388, 389, -1, 386},  // ls3_03
    {390, 390, -1, 388},  // ls3_05
    {391, 391, -1, 389},  // ls3_06
    {392, 392, -1, 390},  // ls3_07
    {393, 394, -1, 392},  // ls3_09
    {395, 395, -1, 387},  // ls3_04
    {396, 398, -1, 394},  // ls3_11
    {399, 400, -1, 395},  // ls3_12
    {401, 404, -1, 396},  // ls3_13
    {0, 353, -1, 406},  // ls4_11
    {354, 405, -1, 397},  // ls4_01
    {406, 406, -1, 408},  // ls4_13
    {407, 407, -1, 400},  // ls4_05
    {408, 408, -1, 399},  // ls4_04
    {409, 415, -1, 406},  // ls4_11
    {416, 416, -1, 407},  // ls4_12
    {0, 66, -1, 36},  // mi1_01
    {67, 67, -1, 40},  // mi1_05
    {68, 68, -1, 36},  // mi1_01
    {69, 69, -1, 43},  // mi1_08
    {70, 70, -1, 41},  // mi1_06
    {71, 72, -1, 42},  // mi1_07
    {73, 73, -1, 37},  // mi1_02
    {74, 76, -1, 39},  // mi1_04
    {0, 77, -1, 47},  // mi2_01
    {78, 78, -1, 52},  // mi2_06
    {79, 79, -1, 49},  // mi2_03
    {80, 82, -1, 54},  // mi2_08
    {0, 84, -1, 58},  // mi3_01
    {85, 88, -1, 63},  // mi3_06
    {0, 89, -1, 64},  // mi4_01
    {90, 90, -1, 69},  // mi4_06
    {91, 91, -1, 78},  // mi4_15
    {92, 94, -1, 77},  // mi4_14
    {0, 135, -1, 119},  // sp1_01
    {136, 136, -1, 120},  // sp1_02
    {137, 138, -1, 124},  // sp1_06
    {0, 141, -1, 126},  // sp2_01
    {142, 143, -1, 133},  // sp2_08
    {144, 146, -1, 126},  // sp2_01
    {147, 149, -1, 127},  // sp2_02
    {0, 152, -1, 136},  // sp3_01
    {153, 156, -1, 137},  // sp3_02
    {157, 160, -1, 138},  // sp3_03
    {0, 161, -1, 143},  // sp4_01
    {162, 162, -1, 147},  // sp4_05
    {163, 163, -1, 145},  // sp4_03
    {164, 165, -1, 149},  // sp4_07
    {166, 166, -1, 157},  // sp4_16
    {167, 167, -1, 153},  // sp4_12
    {168, 168, -1, 152},  // sp4_11
    {169, 169, -1, 154},  // sp4_13
    {170, 170, -1, 158},  // sp4_17
    {171, 171, -1, 154},  // sp4_13
    {172, 172, -1, 155},  // sp4_14
    {0, 101, -1, 79},  // ta1_01
    {102, 105, -1, 82},  // ta1_04
    {0, 106, -1, 88},  // ta2_01
    {107, 107, -1, 91},  // ta2_04
    {108, 108, -1, 88},  // ta2_01
    {109, 111, -1, 93},  // ta2_06
    {0, 113, -1, 94},  // ta3_01
    {114, 114, -1, 95},  // ta3_02
    {115, 115, -1, 97},  // ta3_03
    {116, 117, -1, 98},  // ta3_04
    {123, 123, 811, 112},  // ta4_10
    {123, 123, 812, 114},  // ta4_11/up
    {0, 118, -1, 103},  // ta4_01
    {119, 120, -1, 104},  // ta4_02
    {121, 121, -1, 103},  // ta4_01
    {122, 122, -1, 115},  // ta4_12
    {123, 123, -1, 106},  // ta4_04
    {124, 423, -1, 116},  // ta4_13
    {228, 999, -1, 227},  // wa1_26
    {0, 225, -1, 202},  // wa1_01
    {226, 227, -1, 203},  // wa1_02
    {275, 420, -1, 234},  // wa2_06
    {421, 999, -1, 253},  // wa2_25
    {0, 274, -1, 229},  // wa2_01
    {0, 999, -1, 278},  // wa3_25
    {0, 999, -1, 304},  // wa4_26
};
constexpr MapDepth kMapDepths[] = {
    {0, 12},
    {1, -330},
    {2, -215},
    {3, -138},
    {4, 12},
    {5, -60},
    {6, 25},
    {7, 0},
    {8, 0},
    {9, -70},
    {10, -70},
    {11, 30},
    {12, 30},
    {13, 0},
    {14, 50},
    {15, 0},
    {16, -140},
    {17, 0},
    {18, 0},
    {19, -138},
    {20, -400},
    {21, 0},
    {22, -65},
    {23, -65},
    {24, -65},
    {25, 0},
    {26, 0},
    {27, 0},
    {28, -88},
    {29, -100},
    {30, -20},
    {31, 175},
    {32, 0},
    {33, 188},
    {34, -238},
    {36, 150},
    {37, 0},
    {38, 0},
    {39, 0},
    {40, -78},
    {41, 0},
    {42, 0},
    {43, -150},
    {44, -68},
    {45, -88},
    {46, 0},
    {47, -250},
    {48, -98},
    {49, 0},
    {50, -112},
    {51, -38},
    {52, 38},
    {53, 112},
    {55, 0},
    {56, 0},
    {57, 0},
    {58, 0},
    {59, 0},
    {60, -148},
    {61, 0},
    {62, 0},
    {63, 0},
    {64, 0},
    {65, 0},
    {66, 0},
    {67, 0},
    {68, 0},
    {69, 0},
    {70, 0},
    {71, -160},
    {72, 0},
    {73, -275},
    {74, -88},
    {75, 0},
    {76, 0},
    {77, -150},
    {78, 138},
    {79, 0},
    {80, -100},
    {81, 0},
    {82, -60},
    {83, -38},
    {84, -115},
    {85, 0},
    {86, 0},
    {87, 50},
    {88, 0},
    {89, 138},
    {90, 0},
    {91, 0},
    {92, 90},
    {93, 50},
    {95, -550},
    {96, 0},
    {98, 0},
    {99, 0},
    {100, -100},
    {101, -138},
    {102, -165},
    {103, -148},
    {104, 138},
    {105, 0},
    {106, -165},
    {107, 0},
    {110, 138},
    {111, 0},
    {112, 0},
    {113, -25},
    {114, -50},
    {115, 0},
    {116, -50},
    {117, 0},
    {118, 0},
    {119, 0},
    {120, 0},
    {122, 0},
    {124, 0},
    {125, -112},
    {127, 0},
    {128, 0},
    {129, 0},
    {130, -148},
    {131, 0},
    {132, 0},
    {133, 0},
    {134, 0},
    {135, 100},
    {136, -62},
    {137, 0},
    {138, -120},
    {139, 0},
    {140, 0},
    {141, -50},
    {142, 0},
    {143, -75},
    {144, -75},
    {146, 0},
    {147, 0},
    {148, 0},
    {149, -50},
    {150, 0},
    {151, 25},
    {152, 0},
    {153, 0},
    {155, 0},
    {156, -148},
    {157, 0},
    {158, 0},
    {159, 138},
    {160, 12},
    {161, -100},
    {162, 0},
    {163, 0},
    {164, 30},
    {165, -141},
    {166, 0},
    {167, 0},
    {168, -25},
    {169, -25},
    {170, -200},
    {171, -135},
    {172, 0},
    {173, 112},
    {174, -145},
    {175, 0},
    {176, 0},
    {177, -145},
    {178, 0},
    {179, -95},
    {180, 0},
    {181, 0},
    {183, 0},
    {184, 0},
    {185, -105},
    {186, -90},
    {187, -235},
    {188, -50},
    {189, -138},
    {190, -375},
    {192, 0},
    {193, 75},
    {194, 0},
    {195, 0},
    {196, 0},
    {197, 0},
    {198, 35},
    {199, -38},
    {200, -165},
    {201, 0},
    {202, 0},
    {203, -138},
    {204, 138},
    {205, 138},
    {206, -138},
    {207, -138},
    {208, 0},
    {210, 40},
    {211, 0},
    {212, 138},
    {213, -30},
    {214, 0},
    {215, 0},
    {216, 0},
    {217, -50},
    {218, 20},
    {219, -110},
    {220, -10},
    {221, 0},
    {222, 25},
    {223, 0},
    {224, 12},
    {225, 12},
    {226, 12},
    {227, 12},
    {228, 12},
    {229, 12},
    {230, 0},
    {231, 0},
    {232, 0},
    {233, -100},
    {234, -100},
    {235, -100},
    {236, -50},
    {237, -75},
    {238, -65},
    {239, 0},
    {240, 0},
    {241, -75},
    {242, 0},
    {243, -50},
    {244, 0},
    {245, 0},
    {246, 0},
    {247, 0},
    {248, -50},
    {249, 112},
    {250, 0},
    {252, 0},
    {253, 0},
    {256, 0},
    {257, 0},
    {258, 0},
    {259, 0},
    {260, 0},
    {261, 0},
    {262, 0},
    {263, 0},
    {264, 0},
    {265, -47},
    {266, -150},
    {267, 0},
    {268, -10},
    {269, 0},
    {270, 90},
    {271, 100},
    {272, 0},
    {273, 0},
    {274, 25},
    {275, 0},
    {276, 0},
    {277, 100},
    {278, -148},
    {279, -95},
    {280, -95},
    {281, -80},
    {282, 92},
    {284, 0},
    {285, -149},
    {286, -95},
    {287, -30},
    {288, -62},
    {289, 0},
    {291, -98},
    {292, 0},
    {293, 0},
    {294, 0},
    {295, -175},
    {296, -50},
    {297, 0},
    {298, -90},
    {299, 0},
    {300, 75},
    {301, 0},
    {302, 0},
    {303, 0},
    {304, -35},
    {305, 0},
    {306, 100},
    {307, -135},
    {308, 0},
    {309, -148},
    {310, -148},
    {311, 0},
    {312, -112},
    {313, 0},
    {315, -50},
    {316, 0},
    {317, 100},
    {318, 0},
    {320, 0},
    {321, 0},
    {322, 0},
    {323, -150},
    {324, -150},
    {325, 0},
    {327, 0},
    {328, 0},
    {329, 0},
    {330, 0},
    {331, 0},
    {332, -148},
    {333, -75},
    {334, 75},
    {335, 0},
    {336, 0},
    {337, -288},
    {339, 0},
    {340, -175},
    {341, -175},
    {342, 0},
    {343, -148},
    {344, -10},
    {345, -75},
    {346, 0},
    {347, -148},
    {348, 0},
    {349, 0},
    {350, 0},
    {351, 0},
    {352, 0},
    {353, 0},
    {354, 0},
    {355, 0},
    {356, 0},
    {357, 0},
    {358, 0},
    {359, 0},
    {360, 0},
    {362, 0},
    {363, -315},
    {364, -310},
    {365, -148},
    {366, -148},
    {367, 0},
    {368, 0},
    {369, 0},
    {370, -250},
    {371, -310},
    {372, -148},
    {373, 0},
    {374, 0},
    {376, 0},
    {377, 0},
    {378, -148},
    {379, 0},
    {380, 1240},
    {381, 1240},
    {382, 620},
    {383, -62},
    {385, 0},
    {386, 0},
    {387, -150},
    {388, -250},
    {389, -200},
    {391, 0},
    {392, 150},
    {393, 250},
    {394, -525},
    {395, 95},
    {396, -525},
    {397, -525},
    {398, -525},
    {399, -525},
    {400, -275},
    {401, -490},
    {402, -500},
    {403, -475},
    {405, -150},
    {407, 60},
    {408, -75},
    {409, 0},
    {410, -490},
    {411, 0},
    {413, -260},
    {414, 0},
    {415, -1300},
    {416, -1312},
    {417, -1262},
    {418, 75},
    {419, 75},
    {421, -125},
    {422, -125},
    {423, 0},
    {424, 0},
    {425, 1600},
    {426, 1860},
    {427, 1762},
    {429, 0},
    {430, 150},
    {431, 250},
    {432, 250},
    {434, -150},
    {436, -275},
    {437, -490},
    {438, -475},
    {439, -500},
    {441, 1550},
    {444, -860},
    {445, -860},
    {447, 0},
    {448, -490},
    {449, -1300},
    {450, -1312},
    {451, -1275},
    {452, 75},
    {453, 75},
    {454, 75},
    {455, 1200},
    {456, 1200},
    {457, 0},
    {458, -125},
    {459, -125},
    {460, 1},
    {461, 75},
    {467, -1860},
    {468, 58},
    {469, -285},
};
constexpr MapLevel kMapLevels[] = {
    {24, 0, 11, 0, 14, 0, 10},  // an1
    {25, 11, 10, 14, 12, 10, 12},  // an2
    {26, 21, 15, 26, 16, 22, 4},  // an3
    {27, 36, 12, 42, 11, 26, 9},  // an4
    {32, 48, 15, 53, 18, 35, 39},  // flipside
    {33, 63, 14, 71, 17, 74, 30},  // flopside
    {16, 77, 5, 88, 9, 104, 3},  // gn1
    {17, 82, 6, 97, 8, 107, 5},  // gn2
    {18, 88, 15, 105, 15, 112, 3},  // gn3
    {19, 103, 17, 120, 23, 115, 11},  // gn4
    {0, 120, 6, 143, 7, 126, 4},  // he1
    {1, 126, 9, 150, 11, 130, 8},  // he2
    {2, 135, 9, 161, 9, 138, 4},  // he3
    {3, 144, 12, 170, 11, 142, 11},  // he4
    {28, 156, 12, 181, 12, 153, 9},  // ls1
    {29, 168, 18, 193, 26, 162, 13},  // ls2
    {30, 186, 13, 219, 14, 175, 10},  // ls3
    {31, 199, 12, 233, 11, 185, 7},  // ls4
    {4, 211, 11, 244, 14, 192, 8},  // mi1
    {5, 222, 11, 258, 14, 200, 4},  // mi2
    {6, 233, 6, 272, 5, 204, 2},  // mi3
    {7, 239, 15, 277, 20, 206, 4},  // mi4
    {12, 254, 7, 297, 10, 210, 3},  // sp1
    {13, 261, 10, 307, 10, 213, 4},  // sp2
    {14, 271, 7, 317, 8, 217, 3},  // sp3
    {15, 278, 16, 325, 21, 220, 11},  // sp4
    {8, 294, 9, 346, 15, 231, 2},  // ta1
    {9, 303, 6, 361, 5, 233, 4},  // ta2
    {10, 309, 9, 366, 9, 237, 4},  // ta3
    {11, 318, 16, 375, 17, 241, 8},  // ta4
    {20, 334, 26, 392, 26, 249, 3},  // wa1
    {21, 360, 25, 418, 26, 252, 3},  // wa2
    {22, 385, 25, 444, 25, 255, 1},  // wa3
    {23, 410, 26, 469, 26, 256, 1},  // wa4
};
