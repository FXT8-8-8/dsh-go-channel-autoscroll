# dsh-go 渠道自动定位（LSPosed 模块）

模型选择弹层渠道过多时，`_ChannelBar` 横向 `ListView.separated` 不会自动滚到当前渠道。本模块在 LSPosed 中注入 `io.github.ccch1mneyyy.dsh_app`（dsh-go App），通过 Dart AOT inline hook 在面板每次打开时把选中渠道滚进视野。

## 原理与限制

- 只挂 3 个函数：`_ChannelBar.build`（0x3931a40）、`showModelSheet`（0x2968a84）、`ScrollController` 构造内部（0x1c96664，写 `field_23` 之前）。
- 目标偏移按渠道总数均分估算，并在上限 1390px 内 clamp（实测渠道栏 maxScrollExtent≈1405，超出会触发 `ScrollPosition` 校正打断胶囊高亮动画，出现选中态错位）。
- 定位是估算的，**不保证居中**；渠道数量大幅变化时末尾渠道可能偏左。
- 强制开启无障碍、语义树微调、`jumpTo` 校正等路线均已废弃（高亮错位或闪退）。

## 构建

```sh
sh build.sh
```

产物在 `../安装包/`，签名文件 `build/debug.jks` 首次构建自动生成。

## 使用

LSPosed 中启用模块，作用域勾选 `io.github.ccch1mneyyy.dsh_app`（dsh-go），强停并重开 dsh-go，点「选择模型」即可。

桌面图标已隐藏（无 `LAUNCHER` activity），LSPosed 模块列表仍显示图标。

## 适配版本

偏移针对当前 dsh-go 的 `libapp.so`（Dart 3.13.5 AOT 快照）。App 升级后偏移可能失效，需重新用 blutter 分析定位。
