# Nscry 二维码插件

安装 `nskry-qr.nskryplugin` 后，在截图工具栏点「二维码」，或在「设置 → 快捷键」搜索「二维码」，给「框选二维码并打开链接」绑定组合键。快捷键默认为空。快捷键触发时，框选完成并松开鼠标即可打开链接。

识别在本机完成，无需 OCR、模型或联网服务。识别出单个 HTTP 或 HTTPS 链接时，插件直接交给 Windows 默认浏览器。请只扫描可信来源。插件不检查网站信誉，不会在打开前请求确认。普通文本、非网页协议和多个不同的识别结果都会显示提示，不启动浏览器。识别失败时请框选完整的单个码，尽量缩小周围空白。大图会降采样，超过 6400 万像素或单边超过 32768 像素时请缩小选区。

## 构建和测试

在已配置的 Release x64 构建目录执行以下命令。

```powershell
cmake --build build/verify --config Release --target NskryQrTests
ctest --test-dir build/verify -C Release -R '^NskryQrTests$' --output-on-failure
```

安装包生成到 `installer/bundled/nskry-qr.nskryplugin`。自动化测试使用固定二维码矩阵，不访问网页。实际入口可用本地 HTTP 服务显示两张不同路径的二维码，分别通过工具栏和快捷键打开，检查浏览器请求的路径及查询参数。

## 第三方代码

`third_party/quirc` 包含 [quirc](https://github.com/dlbeer/quirc/tree/92ebeb5430247769c13c7836e6855fd75b75c850) 的 lib 目录及 ISC 许可证，提交为 `92ebeb5430247769c13c7836e6855fd75b75c850`。解码器静态链接到插件，随包附带 `quirc-LICENSE.txt`。
