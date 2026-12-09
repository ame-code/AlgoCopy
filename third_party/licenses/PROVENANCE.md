# 第三方许可证溯源说明（Provenance）

本文件记录 `third_party/licenses/` 下各许可证正文的**来源、对应依赖版本与校验值**，用于发行包（ZIP / VSIX）的许可溯源核对。所收录的均为许可证**正文原文**（非摘要）。生成/核对日期：2026-12-09。

## 组件与版本

| 组件 | 版本 | 在发行包中的形态 |
| --- | --- | --- |
| LLVM / Clang | **23.1.5** | 命令行程序链接 LLVM/Clang 库；`clang-resource/include` 内置 322 个 Clang 头文件 |
| zlib | **1.3.1** | 命令行程序静态链接（LLVM 链接期依赖） |
| Zstandard / zstd | **1.5.7** | 命令行程序静态链接（LLVM 链接期依赖） |

LLVM 版本证据：随包 CLI 运行 `algocopy --version` 输出 `algocopy 0.1.0 (LLVM 23.1.5)`；构建时 CMake 选定的 Clang 资源目录为 `.../lib/clang/23`，`clang-resource/include` 共 322 个文件，每个头文件顶部均带 `SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception`。

## 许可证正文来源与校验值（SHA256）

| 文件 | 对应组件 | 来源 | SHA256 |
| --- | --- | --- | --- |
| `LICENSE-LLVM.txt` | LLVM / Clang 23.1.5 | https://llvm.org/LICENSE.txt （Apache-2.0 WITH LLVM-exception，含 LLVM 例外条款与旧版 NCSA） | `288945EFFB7ACEFDFFD5A973C6D89E7CD4E380C1B9B5865CC11FC1179DAD037A` |
| `LICENSE-APACHE-2.0.txt` | Apache License 2.0 正文 | Apache Software Foundation 标准全文（同上 LLVM 许可所引用的 Apache 2.0 正文） | `69849221BFB90053DE2134EF5E6D540287B4B98062326492F1F96F5DA685524B` |
| `LICENSE-zlib.txt` | zlib 1.3.1 | zlib 1.3.1 源码发布包内的 `LICENSE` 文件（Copyright (C) 1995-2022 Jean-loup Gailly and Mark Adler） | `845EFC77857D485D91FB3E0B884AAA929368C717AE8186B66FE1ED2495753243` |
| `LICENSE-zstd.txt` | zstd 1.5.7 | zstd 1.5.7 源码发布包内的 `LICENSE` 文件（BSD 3-Clause，Copyright (c) Meta Platforms, Inc. and affiliates） | `7055266497633C9025B777C78EB7235AF13922117480ED5C674677ADC381C9D8` |

说明：LLVM 的 Windows 预编译发行包只带有指向型 `include/llvm/Support/LICENSE.TXT`，未附顶层许可证正文；因此 `LICENSE-LLVM.txt` 采用 https://llvm.org/LICENSE.txt 的权威正文（该正文即 LLVM 项目当前许可，SPDX 标识 `Apache-2.0 WITH LLVM-exception`），与实际内嵌的 Clang 23.1.5 头文件上标注的许可一致。zlib / zstd 的许可证正文直接取自对应版本源码包。

## 发放时如何复核

1. 解压 ZIP 或 VSIX，取出 `third_party/licenses/` 下四个文件（VSIX 内为 `extension/third_party/licenses/`）。
2. 计算 SHA256，应与上表一致；不一致说明材料被替换或版本不符。
3. ELF/PE 无法直接反查链接库版本，但 `algocopy --version` 会打印 `LLVM 23.1.5`，可与本表对照。
