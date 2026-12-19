# MikuMikuDayo 1.41 との互換性

セットアップ、互換性テスト、パッケージ作成には、[公式の 1.41 リリース](https://github.com/pennennennennennenem/MikuMikuDayo/releases/tag/MikuMikuDayo141)を使用します。
以前の配布物を使っている場合は、リポジトリのルートで `make setup` を再実行してください。
取得スクリプトは [ロックファイル](../deps/mikumikudayo.lock)の SHA-256 と ZIP を照合し、展開したファイルを検証してから既存の配布物を置き換えます。

## 1.30 からの変更点

- [配布対象](../deps/mikumikudayo-runtime.manifest)の `postprocess/` には、上流 1.40 で追加された TAA と ikLensGhost が含まれます。
- ikLensGhost などで FX パスの `type` が省略されている場合は、上流と同じく `postprocess` として読み込みます。
- FX の `blendDesc.renderTarget0.renderTargetWriteMask` に `"NONE"` を指定すると、対象のカラーバッファへの書き込みを無効にできます。従来の `colorWriteMask` も読み込めます。
- 保存する `.dayo` の `dayoVer` は 141 です。ファイル形式のバージョンは引き続き 3 です。

## 検証範囲

`upstream_compat` テストでは、展開済みの配布物がロックファイルと一致することを確認し、同梱 FX の読み込み、リンク、シェーダーの検査を行います。
Windows 版での保存と再読み込み、GPU の描画結果の一致は別途検証が必要です。
[上流の更新履歴](https://github.com/pennennennennennenem/MikuMikuDayo/blob/MikuMikuDayo141/update.md)にある UI 操作やデフォーマからのレイトレーシングなど、全機能の移植を示すものではありません。

以前の実装と検証の記録は [1.30 との互換性](upstream-1.30.md)と [Dayo 互換性調査](dayo-audit/README.md)を参照してください。
