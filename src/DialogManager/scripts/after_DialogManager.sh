set -eu
source_dir=$(CDPATH= cd -- "$(dirname -- "$0")/../DialogManager/src/res" && pwd)
repo_root=$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd)
destination="${CLOUD_REBUILD_SDK_ROOT:-$repo_root}/lib/res"
mkdir -p "$destination"
cp -R "$source_dir/." "$destination/"
