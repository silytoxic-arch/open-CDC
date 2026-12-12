# macOS 离线 CDC 对比的完整时钟名

离线报告的 **Compare** 在两条箭头下列出被缩写的时钟全名，长名称换行显示。**Save SVG** 将全名区与箭头、计数和筛选范围写进同一个独立文件。跨页的两个方向共用同一全名区，切换起始方向时保留名称与卡片短名的对应关系。

## 本机验证

测试环境为 macOS 15.3.1、arm64、Apple Clang 17.0.0 和 Qt 6.10.3 Release。

```sh
cmake --build build --config Release --target opencdc-gui --parallel 2
ctest --test-dir build -C Release -R '^gui\.clock_topology$' --output-on-failure --no-tests=error
ctest --test-dir build -C Release --parallel 5 --output-on-failure --no-tests=error
bash tools/macos/check-app-launch.sh /path/to/OpenCDC.app
```

- 时钟域图回归检查位于第 1 页和第 2 页的两个方向共用一个 SVG 全名区。用例包含相同后缀、需要多行显示和带 XML 转义字符的长时钟名。
- 完整 CTest 共 1093 项，全部通过。签名应用完成合成、混合判定、Cam2DVI 和 Colorlight ECP5 的 Cocoa 检查。
- 用本机 Chrome 打开离线报告，分别从正反两个方向发起跨页对比，并在反向对比中实际点击 **Save SVG**。核对两条箭头、完整时钟名、仅违规筛选和时钟名搜索。浏览器记录的报告资源请求只使用文件和 Blob URL。
- 在 Quick Look 打开浏览器下载的 SVG，核对完整名称和计数。Apple Silicon 应用通过签名和冷启动检查，测试退出后复查为 0 个 OpenCDC 进程。
