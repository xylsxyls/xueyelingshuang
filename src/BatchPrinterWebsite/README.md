# BatchPrinter 批量打印助手官网

网站提供中文及英文的首页、下载中心、使用指南和隐私说明。维护入口为 `site.json`，页面与双语文案由 `build.py` 生成。Windows 安装包取自仓库 `common/BatchPrinter`。

在本目录使用 Python 3 执行以下命令。

```sh
python build.py
python verify.py
python serve.py
```

Windows 也可运行 `start-preview.bat`，然后访问 http://127.0.0.1:4173/ 。生成的网页、资源副本和供下载的安装包都在 `cache/dist/`。发布网站时部署这个目录的内容。`cache/` 已由 Git 忽略，提交前可整目录删除，下次运行 `python build.py` 会重新生成。

更新发布时先生成客户端安装包，再将文件名、版本、发布日期和 SHA-256 登记到 `site.json`，重新生成并核验。macOS 和 Linux 的下载项以实际发布文件为准。部署到其他域名时同步修改 `site_url` 后重建。

原官网的托管项目绑定保存在 `.openai/hosting.json`。从本目录执行构建和校验后，托管配置读取 `cache/dist`。自行部署 Nginx 时使用 `deploy/` 中的配置示例。

临时切换域名时，为 `build.py` 和 `verify.py` 传入相同的 `--site-url https://目标域名`。重新构建会清理已从下载清单移除的本地安装包。
