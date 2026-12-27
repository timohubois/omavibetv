// RGB roles: background, foreground, bright foreground, accent, urgent (bar.active).
// Shared by the native panel and the embedded remote. The display reports
// RGB565 colors, so ignore the low bits lost in the round trip.
var palettes = {
  'Anduril Bluechip':'0a0b0cd6d4cdefeeea3d7bffd8414f',
  'Catppuccin':'1e1e2ecdd6f4cdd6f489b4faf38ba8',
  'Catppuccin Latte':'eff1f54c4f694c4f691e66f5d20f39',
  'Ethereal':'060b1effceadffcead7d82d9ed5b5a',
  'Everforest':'2d353bd3c6aad3c6aa7fbbb3e67e80',
  'Flexoki Light':'fffcf0100f0f100f0f205ea6d14d41',
  'Gruvbox':'282828d4be98d4be987daea3ea6962',
  'Hackerman':'0b0c16ddf7ffddf7ff82fb9c50f872',
  'Jade Horse':'142620dfede5f0faf48bcbb1d88d91',
  'Kanagawa':'1f1f28dcd7badcd7badcd7bac34043',
  'Last Horizon':'0c0b0cfafcfbe2dddcb59790c38b7b',
  'Lumon':'16242dd6e2eef2fcff8bc9eb4d86b0',
  'Lupine':'fafafa2121210000003264ebc900c4',
  'Matte Black':'121212bebebebebebee68e0dd35f5f',
  'Miasma':'222222c2c2b0c2c2b078824b685742',
  'Nord':'2e3440d8dee9d8dee981a1c1bf616a',
  'Retro 82':'05182ef6dcacf6dcacfaa968f85525',
  'Ristretto':'2c2525e6d9dbe6d9dbf38d70fd6883',
  'Rosé Pine':'faf4ed57527957527956949fb4637a',
  'Solitude':'101315cacccca5aeb4798186565d60',
  'Starship':'1c1c1ef5f5f7ffffffff9f0aff5f4a',
  'Tokyo Night':'1a1b26a9b1d6c0caf57aa2f7f7768e',
  'Vantablack':'000000ffffffffffff8d8d8da4a4a4',
  'White':'ffffff0000000000006e6e6e2a2a2a'
};

function themeFor(colors) {
  if (!colors) return ""
  return Object.keys(palettes).find(k => palettes[k].slice(0, colors.length).match(/../g).every((v,i) =>
    ((parseInt(v,16) ^ parseInt(colors.slice(2*i,2*i+2),16)) & (i%3 === 1 ? 252 : 248)) === 0)) || ""
}
