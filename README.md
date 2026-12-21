# HakoCast

HakoCast は、PC に保存した動画を iPhone や iPad で再生するアプリです。動画を iPhone や iPad にコピーする必要はありません。PC で HakoCast Server を起動しておけば、同じ Wi-Fi につながっている iPhone や iPad で見たい動画をすぐに開けます。Android TV 用のアプリもあります。

機能や使いかたは、[サポートページ](https://motokijinde.github.io/hakocast/)で紹介しています。

## ソースの構成
| フォルダ | 内容 | 言語 |
| :--- | :--- | :--- |
| `HakoCast` | iPhone・iPad 用アプリ | Swift |
| `HakoCastServer` | Mac 用アプリ（HakoCast Server） | Swift |
| `HakoCastServerWin` | Windows 用アプリ（HakoCast Server） | C# |
| `HakoCastTV` | Android TV 用アプリ（Google Play ストアには出していません） | Kotlin |
| `HakoCastCore` | 動画の管理、変換、配信の共通処理 | C++ |
| `docs` | サポートページ | HTML |

使用しているライブラリとライセンスは、[third_party](HakoCastCore/third_party/README.md) にあります。

## 履歴
| バージョン | 内容 |
| :--- | :--- |
| 0.1 | 最初のバージョン |
| 0.2 | Windows 版の HakoCast Server を追加 |
| 0.3 | Android TV 版を追加。TV とは6桁の番号でペアリング |
