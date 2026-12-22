export const BCMONSTER_HOST = 'stratum.bcmonster.com';

// Coin IDs are persisted by the firmware. Ports are the BCMonster Standard tier for Bitaxe.
export const BCMONSTER_COINS = [
  {value: 1, label: 'Bitcoin (BTC)', poolPort: 3333, soloPort: 3335},
  {value: 2, label: 'Peercoin (PPC)', poolPort: 1111, soloPort: 1113},
  {value: 3, label: 'DigiByte (DGB, SHA-256d)', poolPort: 4444, soloPort: 4446},
  {value: 4, label: 'Bitcoin Cash (BCH)', poolPort: 3555, soloPort: 3557},
  {value: 5, label: 'Bitcoin II (BC2)', poolPort: 7777, soloPort: 7779},
  {value: 6, label: 'Bitcoin Cash II (BCH2)', poolPort: 8888, soloPort: 8890},
  {value: 7, label: 'eCash (XEC)', poolPort: 2222, soloPort: 2224},
  {value: 8, label: 'Fractal Bitcoin (FB)', poolPort: 5555, soloPort: 5557},
];

// Coins mined elsewhere than BCMonster (no preset port).
export const OTHER_COINS = [
  {value: 9, label: 'Litecoin Cash (LCC)'},
  {value: 10, label: 'BDLXS (BXL)'},
];

export const POOL_COINS = [{value: 0, label: 'Auto'}, ...BCMONSTER_COINS, ...OTHER_COINS];

export function isPoolCoin(value: unknown): value is number {
  return POOL_COINS.some(coin => coin.value === value);
}
