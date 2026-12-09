// Speed under which a shot is accurate: 34% of the weapon's maximum speed, rounded (AK-47 215 -> 73, M4A1-S 225 -> 77).
const ACCURACY_RATIO = 0.34;

const WEAPON_MAX_SPEEDS = {
  'AK-47': 215,
  'M4A1-S': 225,
  'M4A4': 225,
  'AWP': 200,
  'SSG 08': 230,
  'Galil AR': 215,
  'FAMAS': 220,
  'SG 553': 210,
  'AUG': 220,
  'Desert Eagle': 230,
  'USP-S': 240,
  'Glock-18': 240,
};

function accuracyLimit(maxSpeed) {
  return Math.round(maxSpeed * ACCURACY_RATIO);
}

function listWeaponPresets() {
  return Object.entries(WEAPON_MAX_SPEEDS).map(([name, maxSpeed]) => ({ name, maxSpeed, limit: accuracyLimit(maxSpeed) }));
}

module.exports = { ACCURACY_RATIO, accuracyLimit, listWeaponPresets };
