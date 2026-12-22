# Contributing to STAR

[中文](#中文) · [English](#english) · [日本語](#日本語)

## 中文

欢迎提交代码、测试、翻译和文档。贡献采用 STAR 的 [BSD 3-Clause 许可证](LICENSE)。首次贡献时，可以在[贡献者名单](CONTRIBUTORS.md)里写下希望展示的名字。

- **报告问题。** 请在 [Issues](https://github.com/kevin-zf1123/star/issues) 写明 STAR 版本、操作系统、复现步骤、预期和实际结果。笔输入问题请补充设备、驱动和子工具。工程读写问题请说明打开的是文件夹、`.star` 还是 ZIP，以及保存、关闭和重开的顺序。
- **提供样例。** 优先用内置示例或自制小工程复现。只上传有权公开的文件，清除个人路径、分工姓名和签名信息。涉及保存的测试请在副本上进行。
- **提交改动。** 大改动先开 Issue 讨论。每个 PR 聚焦一个问题，大规模前置重构可单独提交。说明动机、设计取舍、验证结果和未测环境。使用 AI 辅助时，可以附上有助于理解设计的提示词。
- **验证行为。** 按 [README](README.md#get-the-source) 构建受影响的组件，给改变的行为补上测试。修改 C/C++ 时运行[下方的检查](#checks)。操作方式有变时，请同步更新[指南](docs/studio.md)和已有译文，包括[中文版](docs/zh/studio.zh.md)。无需更新时请在 PR 中说明。

## English

We welcome code, tests, translations and documentation under the [BSD 3-Clause License](LICENSE). You can add your preferred name to the [contributors list](CONTRIBUTORS.md) with your first contribution.

- **Report a problem.** In your [issue](https://github.com/kevin-zf1123/star/issues), include the STAR version, operating system, steps to reproduce, expected result and observed result. For pen input, name the device, driver and subtool. For file problems, identify the project format (folder, `.star` or ZIP) and describe how you saved, closed and reopened it.
- **Share a minimal example.** Try the built-in sample or a small project you created. Only share files you can publish. Remove personal paths, staff names and signing information. Test saving on a copy.
- **Submit a change.** Discuss larger proposals in an issue first. Focus each pull request on one problem and consider submitting preparatory refactoring separately. Explain the motivation, design choices, test results and any untested environments. If you used AI tools, you can include prompts that clarify a design decision.
- **Verify behavior.** Follow the [build instructions](README.md#get-the-source), build the affected components and test the behavior you changed. Run the [checks below](#checks) for C/C++ edits. Update the [guide](docs/studio.md) and existing translations such as the [Chinese edition](docs/zh/studio.zh.md) when the workflow changes. If no documentation changes are needed, explain why in the PR.

## 日本語

コード、テスト、翻訳、ドキュメントの改善を歓迎します。寄稿には [BSD 3-Clause ライセンス](LICENSE) が適用されます。初めて寄稿するときは、[貢献者一覧](CONTRIBUTORS.md)に希望の名前を追加できます。

- **不具合の報告。** [Issue](https://github.com/kevin-zf1123/star/issues) に STAR のバージョン、OS、再現手順、期待した結果と実際の結果を書いてください。ペン入力の場合は機種、ドライバー、サブツールも記載してください。保存に関する問題では、フォルダー、`.star`、ZIP のどれを開いたか、保存して閉じてから開き直すまでの手順を教えてください。
- **サンプルの共有。** 内蔵サンプルか自作の小さなカットで再現を試してください。公開する権利のあるファイルだけを添付し、個人のパス、担当者名、署名情報を取り除いてください。保存のテストにはコピーを使ってください。
- **変更の提案。** 大きな変更は先に Issue で相談してください。ひとつの PR ではひとつの問題を扱い、準備のための大規模なリファクタリングは別の PR に分けられます。変更の目的、設計の理由、確認結果と未検証の環境を記載してください。AI を使った場合は、設計意図が伝わるプロンプトも添えられます。
- **動作確認。** [ビルド手順](README.md#get-the-source)に従って該当するコンポーネントをビルドし、変更した動作をテストしてください。C/C++ の変更には[下記のチェック](#checks)を実行してください。操作方法が変わる場合は[ガイド](docs/studio.md)と既存の翻訳（[中国語版](docs/zh/studio.zh.md)など）も更新し、更新が不要な場合は理由を PR に記載してください。

## Checks

在仓库根目录指定修改的文件或目录。`--format` 只调整格式，保留头文件顺序。`--check-format` 只检查格式，`--lint` 只运行 cpplint。省略这些选项时同时检查两项。用 `--all` 替代路径可以选择整仓手写源码，跳过生成的注册表和测试数据。

Run the helper at the repository root with the changed files or directories. Use `--format` to format in place and preserve include order, `--check-format` to check formatting alone or `--lint` for cpplint alone. The default runs both checks. Replace the paths with `--all` for all handwritten sources. The helper skips the generated registry and test fixtures.

リポジトリのルートで変更したファイルかディレクトリを指定します。`--format` はインクルード順を保持して整形し、`--check-format` は書式のみ、`--lint` は cpplint のみを確認します。指定がなければ両方を確認します。パスの代わりに `--all` を使うと、生成したレジストリとテストデータを除く手書きのソース全体が対象になります。

```sh
python3 -m pip install "clang-format==21.*" cpplint
python3 tools/ci/lint.py --format src/studio/render/main.cpp
python3 tools/ci/lint.py src/studio/render/main.cpp
python3 tools/ci/lint.py --all --check-format
python3 tools/ci/lint.py --all --lint --summary
```

按改动选择测试。Choose the tests that exercise your change. 変更した機能に合わせてテストを選んでください。

| 组件 / Component / 対象 | 构建与测试示例 / Example / 実行例 |
| --- | --- |
| [Core](README.md#get-the-source) | `cmake --build build/core --target paintman_document_history_contracts`<br>`ctest --test-dir build/core -R '^paintman_document_history_contracts$' --output-on-failure` |
| [Studio](README.md#build-and-run-studio) | `cmake --build build/studio --target retas_studio_appearance`<br>`ctest --test-dir build/studio -R '^retas_studio_appearance$' --output-on-failure` |
