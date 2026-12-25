// Draws the icons and the README banner from the 3D model: npm run icons
const { app, BrowserWindow, nativeImage } = require('electron');
const fs = require('fs');
const path = require('path');

const assets = path.join(__dirname, '../../assets');
const jobs = [
  ...[512, 256, 128].map((s) => ['icon', s, `icons/utm-${s}x${s}.png`]),
  ...[64, 16].map((s) => ['small-icon', s, s === 16 ? 'icons/16x16.png' : 'icons/utm-64x64.png']),
  ['drive', 336, 'drive.png'],
];

app.whenReady().then(async () => {
  try {
    const page = path.join(__dirname, 'build/page.html');
    fs.writeFileSync(page, '<script src="page.js"></script>');
    const window = new BrowserWindow({ show: false });
    await window.loadFile(page);
    for (const [what, size, file] of jobs) {
      // Drawn four times as large and then reduced, for smooth edges.
      const url = await window.webContents.executeJavaScript(`render('${what}', ${size * 4})`);
      const image = nativeImage.createFromDataURL(url).resize({ width: size, quality: 'best' });
      fs.writeFileSync(path.join(assets, file), image.toPNG());
      console.log(file, image.getSize());
    }
    const banner = nativeImage.createFromDataURL(await window.webContents.executeJavaScript('banner(3200)'));
    fs.writeFileSync(path.join(__dirname, '../../../../docs/images/banner.png'), banner.resize({ width: 1600, quality: 'best' }).toPNG());
    console.log('banner.png');
    app.exit(0);
  } catch (e) { console.error(e); app.exit(1); }
});
