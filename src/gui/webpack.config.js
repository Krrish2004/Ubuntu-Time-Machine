const path = require('path');
const HtmlWebpackPlugin = require('html-webpack-plugin');

const common = {
  output: { path: path.resolve(__dirname, 'dist'), filename: '[name].js' },
  resolve: { extensions: ['.ts', '.tsx', '.js'] },
  performance: { hints: false },
  module: {
    rules: [
      {
        test: /\.tsx?$/,
        exclude: /node_modules/,
        use: {
          loader: 'babel-loader',
          options: {
            presets: [
              ['@babel/preset-env', { targets: { electron: '27' } }],
              ['@babel/preset-react', { runtime: 'automatic' }],
              '@babel/preset-typescript',
            ],
          },
        },
      },
      { test: /\.css$/, use: ['style-loader', 'css-loader'] },
      { test: /\.png$/, type: 'asset/resource', generator: { filename: '[name][ext]' } },
      // Pages opened from a file cannot fetch other files, so the model is part of the script.
      { test: /\.glb$/, type: 'asset/inline' },
    ],
  },
};

const icons = {
  ...common,
  name: 'icons',
  target: 'web',
  entry: { page: './tools/icons/page.ts' },
  output: { path: path.resolve(__dirname, 'tools/icons/build'), filename: '[name].js' },
};

module.exports = (env) => (env.icons ? icons : [
  {
    ...common,
    name: 'main',
    target: 'electron-main',
    entry: { main: './src/main/index.ts' },
    node: { __dirname: false },
  },
  { ...common, name: 'preload', target: 'electron-preload', entry: { preload: './src/main/preload.ts' } },
  {
    ...common,
    name: 'renderer',
    target: 'web',
    devtool: false,
    entry: { renderer: './src/renderer/index.tsx' },
    plugins: [new HtmlWebpackPlugin({ template: './src/renderer/index.html' })],
  },
]);
