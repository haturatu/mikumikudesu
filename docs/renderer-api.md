# レンダラー API

Linux で起動中の mikumikudesu に接続し、シーンを編集して画像や動画を書き出せます。操作は同じプロセスの GUI にも反映されます。新しい要求を受け取るたびに GPU やシーンを読み直す必要はありません。

## 起動と接続

リポジトリのルートで Release ビルドを用意し、次のコマンドを実行します。

```bash
export DAYO_SOCKET="$XDG_RUNTIME_DIR/mikumikudesu.sock"
./build/linux-release/mikumikudesu --headless --rpc-socket "$DAYO_SOCKET"
```

`XDG_RUNTIME_DIR` がない環境では、自分だけがアクセスできるディレクトリを `mktemp -d` で作成し、その中の絶対パスを指定します。既存のソケットは上書きしません。

- GUI と一緒に使う場合は `--headless` を外します。`--hidden` は非表示の SDL ウィンドウを使います。
- `--headless` は SDL ウィンドウ、Vulkan サーフェス、スワップチェーンを作成しません。Vulkan 1.3 デバイスとドライバーは必要です。`--probe`、`--frames N`、`--export-video` でも使用できます。
- RPC は既定で無効です。有効にすると再生を停止した状態で待機します。ソケットのモードは 0600 で、接続元の実効 UID を照合します。
- 接続者はプロセスの権限でローカルファイルを読み書きし、シーンを破棄できます。信頼できるクライアントとアセットだけを使用してください。相対パスはレンダラーの作業ディレクトリを基準に解決します。

別の端末で同じ `DAYO_SOCKET` を設定します。Python 3.10 以降で SDK と CLI を使えます。基本機能は標準ライブラリだけで動作します。

```bash
export DAYO_SOCKET="$XDG_RUNTIME_DIR/mikumikudesu.sock"
export PYTHONPATH="$PWD/python"
python -m mikumikudesu call renderer.capabilities
python -m mikumikudesu call renderer.select '{"renderer":"preview"}'
```

```python
from pathlib import Path
from mikumikudesu import Client

client = Client.connect()
model = client.model.load(Path("model.pmx").resolve())
model.load_motion(Path("dance.vmd").resolve())
client.camera.set(position=[0, 1, -4], target=[0, 0, 0], fov=45)
client.renderer.configure(quality="high", samples=4)
job = client.render.frame(frame=120, width=1920, height=1080,
                          output=Path("frame120.png").resolve())
print(job.wait())
```

`client.call("メソッド名", **params)` ですべての操作を呼べます。`client.pixels(640, 480, frame=0)` は同一ホストの `/dev/shm` に一時ファイルを作り、RGBA8 バイト列を返します。GPU からのゼロコピー転送には対応していません。

## 通信仕様

Unix ドメインのストリームソケットを使用します。[JSON-RPC 2.0](https://www.jsonrpc.org/specification) の要求と応答を UTF-8 で 1 行ずつ送ります。引数は名前付きオブジェクトです。1 行は 1 MiB まで、バッチは最大 32 件、同時接続は最大 16 件です。60 秒間通信がなければ切断します。通知には応答しません。

```json
{"jsonrpc":"2.0","id":1,"method":"render.frame","params":{"frame":120,"output":"/tmp/frame120.png"}}
```

| メソッド | パラメーターと動作 |
| --- | --- |
| `scene.load` / `scene.save` / `scene.clear` | 読み書きは `path` に .dayo を指定。保存時の `overwrite` は既定で false。読み込みとクリアは未保存の変更を破棄 |
| `model.load` / `model.list` / `model.remove` | `path` からモデルを追加。一覧の `id` を削除時の `modelId` に指定 |
| `motion.load` / `effect.load` | `path` と必要に応じて `modelId`。モーションは VMD と VMdayo、`replace` で置換可能 |
| `timeline.get` / `timeline.seek` / `timeline.play` / `timeline.pause` | `seek` の `frame` はシーンの範囲に制限。状態には再生位置、FPS、長さを含む |
| `camera.get` / `camera.set` | 正規化されたシーン座標の `target` と `position`、または `yaw`、`pitch`（ラジアン）、`distance`。`fov` は度、`perspective` は真偽値。手動カメラを操作 |
| `light.set` | `direction`、`color` は 3 要素の配列。指定した `frame` または現在フレームにキーを登録 |
| `bone.setTransform` | `modelId`、`name`、`translation`、`rotation`（xyzw）、任意の `physics` と `frame` |
| `morph.setWeight` | `modelId`、`name`、`weight`、任意の `frame` |
| `renderer.capabilities` / `renderer.list` | GPU 機能、要求中と使用中のレンダラー、利用できない理由を取得 |
| `renderer.select` | `renderer` は preview、subayai、bdpt。必要な FX を先に読み込む。代替描画を許す場合は選択時と出力時に `allowFallback: true` を指定 |
| `renderer.configure` | Preview の `quality`（auto、performance、balanced、high）、`exposure`（EV）、出力の `samples`（1〜64） |
| `render.frame` | `output` にファイル名、任意の `frame`。形式は `format` に png、ppm、exr、rgba のいずれかを指定。既定は png |
| `render.sequence` | `output` にディレクトリ、`first` と `last` に両端を含むフレーム範囲。ファイル名は frame_000001.png など。rgba は使用不可 |
| `render.video` | `output` に .mp4、`first`、`last`、任意の `fps` と `codec`（h264、h265、av1）。FFmpeg 対応ビルドで映像のみ出力 |
| `job.status` / `job.cancel` | 応答の文字列 `jobId` を渡す。直近 128 件の状態を保持 |
| `server.shutdown` | レンダラーを終了。未保存の変更は失われる |

各出力は `width` と `height`（既定 1920 × 1080、各 8192 以下、合計 33,554,432 画素以下）、`samples`、`overwrite` を受け取ります。既定では物理演算を先頭から進めます。`preroll: false` は途中のフレームに直接移動するため結果が異なる場合があります。サンプルは表示用 RGBA8 を平均します。EXR は OpenEXR 対応ビルドで RGBA8 から変換した画像です。

同時に実行できる出力は 1 プロセスにつき 1 件です。状態は queued、running、completed、failed、cancelled のいずれかで、`completed` と `total` はフレーム数です。実行中はシーン編集と追加の出力を拒否し、GUI 描画を一時停止します。キャンセルは GPU 処理やエンコードの途中ではなく、処理の区切りで反映されます。出力済みのフレームは残ります。終了時に再生位置と再生フラグを戻します。物理状態のスナップショットは保存しません。

## REST、WebSocket、MCP

Linux で独立した Oat++ ゲートウェイを起動します。単体ビルドには CMake 3.25 以降、C++20 コンパイラー、Ninja、nlohmann/json（Ubuntu では `nlohmann-json3-dev`）が必要です。初回構成時に Oat++、oatpp-swagger、oatpp-websocket を取得します。レンダラーと一緒にビルドする場合は、ルートの CMake に `-DDAYO_BUILD_API_GATEWAY=ON` を指定します。既定では無効です。

```bash
cmake -S src/gateway -B build/gateway -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/gateway --target dayo-gateway
export DAYO_SOCKET="$XDG_RUNTIME_DIR/mikumikudesu.sock"
export DAYO_API_TOKEN="$(openssl rand -hex 32)"
build/gateway/dayo-gateway --port 8765
```

ゲートウェイは 127.0.0.1 で待ち受けます。[Swagger UI](http://127.0.0.1:8765/docs) と付属ファイル、[OpenAPI 仕様](http://127.0.0.1:8765/openapi.json) は認証なしで閲覧できます。JavaScript と CSS はローカルから配信します。操作するには Swagger UI の「Authorize」にトークンだけを入力します。

REST、`POST /rpc`、WebSocket の接続には `Authorization: Bearer <token>` が必要です。トークンには空白を含まない印字可能な ASCII 文字を 32 文字以上使用します。トークンを知るクライアントはファイルの読み書きやシーンの破棄ができます。外部ネットワークに公開しないでください。`server.shutdown` は Unix ソケットからのみ実行できます。

```bash
curl -H "Authorization: Bearer $DAYO_API_TOKEN" http://127.0.0.1:8765/v1/renderer/capabilities
curl -H "Authorization: Bearer $DAYO_API_TOKEN" -H 'Content-Type: application/json' \
  -d '{"frame":0,"output":"/tmp/frame.png"}' http://127.0.0.1:8765/v1/render/frame
```

- [OpenAPI 仕様](generated/openapi.json) に記載された `POST /v1/{グループ}/{操作}` の本文に引数を渡します。出力受付は HTTP 202 です。`GET /v1/jobs/{id}` と `DELETE /v1/jobs/{id}` で進捗確認とキャンセルができます。
- `POST /rpc` には ID 付きの単一 JSON-RPC 2.0 要求を送ります。
- `ws://127.0.0.1:8765/v1/ws` には ID 付きの単一 JSON-RPC 要求を送ります。`job.watch` に `jobId` を指定すると `job.progress` 通知と最終応答が届きます。監視中のキャンセルには別接続を使用します。

Python CLI を使う場合は `dayo-gateway` を PATH に追加すると、従来の `dayo-api web --port 8765` でも起動できます。MCP には引き続き Python の FastMCP を使います。仮想環境で `python -m pip install './python[mcp]'` を実行し、MCP クライアントの起動コマンドを `dayo-api --socket /absolute/path/to/api.sock mcp` に設定します。stdio で renderer_capabilities、scene_load、render_frame、job_status、renderer_command を提供します。レンダラー本体のログは MCP の接続に混ざりません。

## 分散レンダリング

専用のレンダラーを複数起動し、それぞれ別のソケットを割り当てます。同じ絶対パスでプロジェクト、素材、出力ディレクトリを参照できる必要があります。別ホストのワーカーは SSH の Unix ソケット転送などで接続します。

```bash
dayo-api distribute --worker /run/user/1000/a.sock --worker /run/user/1000/b.sock \
  scene.dayo ./frames 0 119 --params '{"width":1280,"height":720}'
```

各ワーカーにプロジェクトを読み込み、連続した範囲を重複なく割り当てます。専用ワーカーの既存シーンは置き換わります。各範囲の先頭まで物理演算を繰り返すため、後半のワーカーの処理量は多くなります。時間方向の履歴を使うエフェクトは境界で差が出る場合があります。障害時の自動再配分は行いません。

## テスト

`ctest --test-dir build/linux-release -R '^renderer_api$' --output-on-failure` で実際の Vulkan デバイスを使うテストを実行できます。

GPU を使わずにゲートウェイを検証するには、仮想環境で `python -m pip install './python[mcp,test]'` を実行してから上記の単体ビルドを構成し、`ctest --test-dir build/gateway --output-on-failure` を実行します。REST の仕様を変更した場合は `build/gateway/dayo-gateway --openapi > docs/generated/openapi.json` で仕様を更新し、`openapi-spec-validator docs/generated/openapi.json` で検証します。

追加の接続テストは、`DAYO_GATEWAY` にビルドした実行ファイルのパスを指定し、同一ホストに FFmpeg 対応の使い捨てワーカーを 2 個起動し、`DAYO_SOCKET` と `DAYO_WORKER` にそれぞれのソケットを設定してから `python tests/renderer_adapter_tests.py` を実行します。
