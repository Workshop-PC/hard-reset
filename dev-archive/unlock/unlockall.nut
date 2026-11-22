// DRAFT - not tested. Hard Reset EE 1.51, for the console command `sqrun unlockall`.
// Signatures read from the shipped compiled scripts (main/gameSystem/player/user.nut):
//   QUser.AddXP(xp, origXP, fromMonster)
//   QUser.CanBuyUpgrade(id)    QUser.IsUpgradeActive(id)    QUser.BuyUpgrade(id, force)
// The user object is ::q_World.GetUser() (used the same way in userProfile.nut).
// Upgrade ids come from the player template (gameplay/base_templates/player/player.nut).

local user = ::q_World.GetUser();

// Optional: also grant XP so level-ups add SkillPoints (comment out if not wanted).
local GRANT_XP = 0;   // e.g. 100000
if (GRANT_XP > 0) {
    try { user.AddXP(GRANT_XP, GRANT_XP, false); print("AddXP " + GRANT_XP + " ok\n"); }
    catch (e) { print("AddXP failed: " + e + "\n"); }
}

local groups = ["kin", "el", "misc"];
local bought = 0, already = 0, failed = 0;
foreach (g in groups) {
    for (local row = 0; row < 5; row++) {
        // tiers in order 0,1,2 so each one's "Required" upgrade is bought first
        for (local tier = 0; tier < 3; tier++) {
            local id = g + "_" + row + "_" + tier;
            try {
                if (user.IsUpgradeActive(id)) { already++; continue; }
                user.BuyUpgrade(id, true);   // force = true: skip the points/level check
                bought++;
            } catch (e) {
                failed++;
                print("upgrade " + id + " failed: " + e + "\n");
            }
        }
    }
}
print("unlockall: bought " + bought + ", already active " + already + ", failed " + failed + "\n");
