#!/bin/bash

# Extension upload script
#
# Fork of duckdb/scripts/extension-upload-single.sh that additionally publishes
# a SHA256 sidecar (`<name>.duckdb_extension.gz.sha256`, sha256sum format) next
# to every uploaded archive, so clients such as the anofox Python loader can
# verify a download before decompressing it. Keep the argument layout in sync
# with the upstream script so .github/workflows/_extension_deploy.yml can call
# either one.
#
# Note: use the DUCKDB_DEPLOY_SCRIPT_MODE variable to disable dryrun mode. In
# "for_real" mode missing AWS credentials are an error, and every upload is
# downloaded again and compared with its checksum.
#
# DUCKDB_DEPLOY_NIGHTLY=true additionally uploads to
# nightly/<duckdb_version>/<architecture>/. It is an environment variable so that
# the arguments stay those of the upstream script.

# Usage: ./extension-upload.sh <name> <extension_version> <duckdb_version> <architecture> <s3_bucket> <copy_to_latest> <copy_to_versioned> [<path_to_ext>]
# <name>                : Name of the extension
# <extension_version>   : Version (commit / version tag) of the extension
# <duckdb_version>      : Version (commit / version tag) of DuckDB
# <architecture>        : Architecture target of the extension binary
# <s3_bucket>           : S3 bucket to upload to
# <copy_to_latest>      : Set this as the latest version ("true" / "false", default: "false")
# <copy_to_versioned>   : Set this as a versioned version that will not be overwritten
# <path_to_ext>         : (optional) Search this path for the extension

set -e

if [ -z "$8" ]; then
    BASE_EXT_DIR="/tmp/extension"
else
    BASE_EXT_DIR="$8"
fi

if [[ $4 == wasm* ]]; then
  ext="$BASE_EXT_DIR/$1.duckdb_extension.wasm"
else
  ext="$BASE_EXT_DIR/$1.duckdb_extension"
fi

script_dir="$(dirname "$(readlink -f "$0")")"
duckdb_scripts_dir="$script_dir/../duckdb/scripts"

# calculate SHA256 hash of extension binary
cat $ext > $ext.append

( command -v truncate && truncate -s -256 $ext.append ) || ( command -v gtruncate && gtruncate -s -256 $ext.append ) || exit 1

# (Optionally) Sign binary
if [ "$DUCKDB_EXTENSION_SIGNING_PK" != "" ]; then
  echo "$DUCKDB_EXTENSION_SIGNING_PK" > private.pem
  $duckdb_scripts_dir/compute-extension-hash.sh $ext.append > $ext.hash
  openssl pkeyutl -sign -in $ext.hash -inkey private.pem -pkeyopt digest:sha256 -out $ext.sign
  rm -f private.pem
else
  # Default to 256 zeros
  dd if=/dev/zero of=$ext.sign bs=256 count=1
fi

# append signature to extension binary
cat $ext.sign >> $ext.append
rm $ext.sign

# compress extension binary
if [[ $4 == wasm_* ]]; then
  brotli < $ext.append > "$ext.compressed"
else
  gzip < $ext.append > "$ext.compressed"
fi
rm $ext.append

# checksum sidecar of the archive exactly as uploaded (sha256sum format)
if [[ $4 == wasm* ]]; then
  archive_name="$1.duckdb_extension.wasm"
else
  archive_name="$1.duckdb_extension.gz"
fi
sidecar="$ext.compressed.sha256"
digest="$(sha256sum "$ext.compressed" | cut -d' ' -f1)"
printf '%s  %s\n' "$digest" "$archive_name" > "$sidecar"
echo "SHA256($archive_name) = $digest"

cleanup() {
  rm -f "$ext.compressed" "$sidecar"
}

set -e

# Set dry run unless guard var is set
DRY_RUN_PARAM="--dryrun"
if [ "$DUCKDB_DEPLOY_SCRIPT_MODE" == "for_real" ]; then
  DRY_RUN_PARAM=""
fi

# Without an AWS key a dry run has nothing to do, but a real deployment must not
# report success without having uploaded anything
if [ -z "$AWS_ACCESS_KEY_ID" ]; then
  if [ -z "$DRY_RUN_PARAM" ]; then
    echo "ERROR: DUCKDB_DEPLOY_SCRIPT_MODE=for_real, but AWS_ACCESS_KEY_ID is not set: nothing was uploaded" >&2
    cleanup
    exit 1
  fi
  echo "No AWS key found, skipping.."
  cleanup
  exit 0
fi

architecture="$4"

# verify_upload <s3_directory>: download the archive and its sidecar again and
# compare both with the local digest
verify_upload() {
  local verify_dir remote_digest sidecar_digest
  verify_dir="$(mktemp -d)"
  if ! aws s3 cp "$1/$archive_name" "$verify_dir/archive" ||
     ! aws s3 cp "$1/$archive_name.sha256" "$verify_dir/sidecar"; then
    echo "ERROR: cannot download $1/$archive_name and its .sha256 to verify the upload" >&2
    rm -rf "$verify_dir"
    cleanup
    exit 1
  fi
  remote_digest="$(sha256sum "$verify_dir/archive" | cut -d' ' -f1)"
  sidecar_digest="$(cut -d' ' -f1 "$verify_dir/sidecar")"
  rm -rf "$verify_dir"
  if [ "$remote_digest" != "$digest" ] || [ "$sidecar_digest" != "$digest" ]; then
    echo "ERROR: checksum mismatch at $1/$archive_name: local $digest, uploaded $remote_digest, sidecar $sidecar_digest" >&2
    cleanup
    exit 1
  fi
  echo "Verified $1/$archive_name"
}

# upload_to <s3_directory>: upload the archive and its sidecar, then verify them
upload_to() {
  if [[ $architecture == wasm* ]]; then
    aws s3 cp "$ext.compressed" "$1/$archive_name" $DRY_RUN_PARAM --acl public-read --content-encoding br --content-type="application/wasm"
  else
    aws s3 cp "$ext.compressed" "$1/$archive_name" $DRY_RUN_PARAM --acl public-read
  fi
  aws s3 cp "$sidecar" "$1/$archive_name.sha256" $DRY_RUN_PARAM --acl public-read --content-type="text/plain"
  if [ -z "$DRY_RUN_PARAM" ]; then
    verify_upload "$1"
  fi
}

# upload versioned version
if [[ $7 = 'true' ]]; then
  if [ -z "$3" ]; then
    echo "extension-upload.sh called with upload_versioned=true but no extension version was passed"
    cleanup
    exit 1
  fi
  upload_to "s3://$5/$1/$2/$3/$4"
fi

# upload to latest version
if [[ $6 = 'true' ]]; then
  upload_to "s3://$5/$3/$4"
fi

# upload to the nightly path (builds of main): never touches the paths above
if [[ $DUCKDB_DEPLOY_NIGHTLY = 'true' ]]; then
  upload_to "s3://$5/nightly/$3/$4"
fi

# clean up
cleanup
