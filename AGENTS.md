# xlscraft — AGENTS.md（工作手册）

xlscraft 是纯 C++23 的 **.xls（Excel 97-2003 二进制）→ .xlsx** 高保真转换器：
单二进制、零运行时依赖、clean-room 解析器。架构与质量纪律与姊妹项目
[doccraft](https://github.com/congduan/doccraft)（.doc→.docx）完全一致。

## 1. 项目是什么

```
src/cfb/    layer1  [MS-CFB] 容器读取器（继承自 doccraft，命名空间 xlscraft）
src/xls/    layer2  [MS-XLS] BIFF8 解析器（BOF/record 流、Workbook/Worksheet globals、SST、XF、公式）
src/model/  layer3  格式中立 IR（Workbook/Sheet/Cell/Style/Formula/SharedString）
src/xlsx/   layer4  ECMA-376 SpreadsheetML writer（miniz + pugixml）
src/cli/            CLI（convert / inspect）
src/api/            嵌入 C API（buffer in/out，无文件 IO）
src/base/           共享叶（binary.h 字节读取、charset 代码页、utf8 编码）
```

依赖方向（违规即架构破坏）：`cli -> {cfb, xls, xlsx}`、`xlsx -> model`、
`xls -> model`、`{cfb, xls} -> base`、`api -> {cfb, xls, xlsx}`。
`src/xls/` 不得 include `docx/xlsx/cfb` 头；`src/base/` 不依赖任何其他层。
字节序解码只在 `src/base/binary.h`。

## 2. [MS-XLS] 领域速查（与 Word 的结构差异）

- **BIFF8 记录流**：Whole 文件是 512B 扇区里的 record 序列（id:u16, size:u16, data）。
  没有 Word 那种 FIB+流分离——Workbook 流本身就是连续 record 链。
- **关键 record**：BOUNDSHEET(0x0085) 工作表索引、SST(0x00FC) 共享字符串表、
  LABELSST(0x00FD)/LABEL(0x0204) 单元格字符串、NUMBER(0x0203)/RK(0x027E)/MULRK(0x00BD)
  数值、FORMULA(0x0006) 公式、XF(0x00E0) 扩展格式、BOF(0x0809) 子流开始、EOF(0x000A)。
- **子流结构**：Workbook globals → 每个 sheet 一个 BOF..EOF 段 → Chart/宏 sheet。
  解析必须按子流分段，不能平铺扫描。
- **RK 压缩数值**：30 位值 + 2 位标志（÷100 / 整数标记）。
- **SST/LPBS**：字符串带继续记录（Continue）边界，字符串可跨 record——8 位/16 位
  字符标志在每个 Continue 段可变。
- **公式**：RPN token 流（ptg 前缀编码），共享公式（ARRAY/SHRFMLA）+ 表达式解析。
- **格式**：FORMAT(0x041E) 数字格式串、XF→字体/填充/边框/数字格式索引、
  压缩调色板（_builtin 默认 8 色 + PALETTE 覆盖）。
- **加密**：BIFF8 标准 → [MS-OFFCRYPTO] RC4 CryptoAPI（文档头 WriteProtect→
  FilePass 0x002F）；与 doccraft 的 Word 二进制加密不同族（Workbook 流级加密，
  obfuscated双密钥），可复用 base 层的 hash 代码思路但实现独立。
- 规范源：[MS-XLS] v7.0（learn.microsoft.com）。record 全表在
  https://learn.microsoft.com/en-us/openspecs/office_file_formats/ms-xls/

## 3. 构建 / 测试

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

- C++23，`-Wall -Wextra -Wpedantic -Werror`（MSVC /W4 /WX）。
- 二进制：`build/src/cli/xlscraft`。
- Build 开关（默认 ON）：`XLSCRAFT_BUILD_CLI`（OFF = 库形态，WASM/移动端）、
  `XLSCRAFT_BUILD_TESTS`、`XLSCRAFT_WARNINGS_AS_ERRORS`。
- googletest FetchContent（SYSTEM 隔离，防平台 clang -Werror 误伤第三方头）。
- miniz + pugixml FetchContent 固定 tag（3.0.2 / v1.14）。

## 4. 代码规范（与 doccraft 一字不差）

Google C++ Style，`.clang-format`/`.clang-tidy`/`CPPLINT.cfg` 机械强制：
2 空格缩进、80 列、`kConstantName`、`.h`/`.cc`、MIT 文件头（Copyright + SPDX-License-Identifier: MIT）、
header guard `<PATH>_<FILE>_H_`、include 顺序（相关头→C 系统→C++ 标准→
third_party→项目）。include 相对仓库根（"xls/record.h"）。
- 提交前：`cmake --build build --target format-check`。
- 无魔数：record id 常量全在 `src/xls/record_codes.h`（每个 kRecXxx 一行，
  与 docs/RECORD-COVERAGE.md 行对应）。internal.h 放 twip/尺寸/位掩码。
  密集查找表（RK 标志、_builtin 色板）可保留裸值——那是数据不是行为。
- 命名空间：`xlscraft::cfb / xls / model / xlsx`，内部助手 `xls::detail`。
- 错误一律 `std::expected<T, Error>`（Error{std::string}）。**无异常无 try/catch**。
- 单元制：列宽行高内部统一 twips（1/1440 英寸？不——Excel 用字符宽/点，
  内部统一**点×20 = twip 等效**，写 xlsx 时换算；规则见 model/units.h）。
- 属性结构用三态"value + *_set flag"。
- 新文件带 MIT 头：`// Copyright 2026 The xlscraft Authors. All Rights Reserved.` 空注释行 + `// SPDX-License-Identifier: MIT`。
- third_party 不改不升级。
- **传参纪律（doccraft 审计确认的既有水平，不得退化）**：
  `Bytes = std::span<const uint8_t>` 零拷贝视图贯穿解析层；
  `std::string_view` 读路径；IR 对象 const&；sink 参数按值+立即 move。

## 5. 测试规范（TDD，与 doccraft 同款）

- googletest + `gtest_discover_tests`，每个测试文件独立可执行并注册进
  tests/CMakeLists.txt。
- layer1：CfbBuilder 程序化构造容器（继承 doccraft 全套工具）。
- layer2/4：手工装配 Workbook record 流（Put16/Put32 + record 包裹助手
  `Rec(id, payload)`），断言 IR 字段与 sheet1.xml 片段。模板：
  `tests/m1_*_test.cc`、`tests/m2_*_test.cc`。
- 语料：`tests/corpus/`（gen_corpus.py 用 LibreOffice headless 从模板生成
  .xls + .xlsx 基线 + baseline/*.txt 文本基线）。
- 外部真实语料门禁（对齐 doccraft 810 语料口径）：POI test-data（HSSF 目录，
  量大）、GOVDOCS1 xls.zip（by_type 索引直取）、LibreOffice sc/qa。冒烟脚本
  断言成功率与零崩溃，缺失时干净跳过。
- 文本一致性：converted xlsx → soffice → csv 与 .xls → soffice → csv 对比。
- 「转换成功」不是断言；必须断言具体 IR 字段或 XML 元素。

## 6. 文档义务

1. `docs/RECORD-COVERAGE.md`：record 级台账（✅ ◐ ☐ + 测试名）。
2. `docs/KNOWN-SIMPLIFICATIONS.md`：已知简化/边界当天登记。
3. `docs/DESIGN.md` §6 特性清单。
4. README 仅在用法/构建要求变化时更新。

## 7. 一个特性的标准流程

1. 在 docs/RECORD-COVERAGE.md 或 DESIGN §6 找到目标 record，确认 id 与规范节。
2. 先写失败测试（合成字节流 → IR 断言 → sheet XML 断言）。
3. `src/xls/` 解析（record dispatch 集中在 record.cc），IR 字段加进
   `src/model/workbook.h`，`src/xlsx/writer*.cc` 映射。
4. 加 fixture 或语料样本；影响视觉时跑 LibreOffice 截图对比。
5. 全量 ctest 绿、台账与 KNOWN-SIMPLIFICATIONS 更新、单焦 commit
   （`feat:` / `fix:` / `docs:` / `refactor:`，可带 `M<里程碑> batch N` 前缀）。

## 8. 禁止

- 不动 third_party/、build/、.git/；不提交构建产物。
- 不引入新第三方依赖（确需先改 DESIGN §2.1 并记录 license）。
- 不静默 `#pragma` / `-w` 关警告。
- 不提交 Word/Excel 衍生资产（clean-room 纪律同 doccraft）。
- git 提交身份必须是 `congduan <congduan@yeah.net>`。
