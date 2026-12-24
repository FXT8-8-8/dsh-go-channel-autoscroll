# DSH Go渠道自动定位（LSPosed 模块）

模型选择弹层渠道过多时，自动把选中的模型渠道滚进视野。作用域：`io.github.ccch1mneyyy.dsh_app`（dsh-go）。

- 原理：Dart AOT inline hook（4 个函数）+ 真实总宽采集 + 等宽均分估算，详见 `适配手册.md`
- 配置面板：桌面图标打开，三个参数可覆盖（总宽/渠道宽/渠道数），留空动态
- 适配版本：dsh-go 2.3.3 / Dart 3.13.5 / BuildId 826c5a5ee4b521e2f514011b8f1d2c58
- dsh-go 升级后按 `适配手册.md` 适配（仓库自带适配好的 blutter）

## 构建

```sh
sh build.sh
```

产物 `../安装包/`，签名 `build/debug.jks` 首次自动生成。Android 9+（API 28），需 LSPosed。

## 使用

LSPosed 启用模块 → 作用域勾 dsh-go → 强停重开 dsh-go → 点「选择模型」。
