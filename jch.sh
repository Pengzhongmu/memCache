
cd /home/j00808874/memcache/3rdparty/memfabric_hybrid/
git pull;
git branch;
cd /home/j00808874/memcache
git pull;
git  branch;


if [ "$1" = "p" ]; then
    echo "第一个参数是 p"
   cd /home/j00808874/memcache/3rdparty/memfabric_hybrid/;

  bash script/build_and_pack_run.sh --build_mode RELEASE --build_python ON --use_cann ON;

   cd  /home/j00808874/memcache;


   bash script/build_and_pack_run.sh --build_mode RELEASE --build_python ON --use_cann ON;

   cp -rf /home/j00808874/memcache/3rdparty/memfabric_hybrid/output/*.run /home/j00808874/memcache/output/

else
    echo "第一个参数不是 p，实际参数是: $1"
fi

cp -rf /home/j00808874/config/ /usr/local/memcache_hybrid/latest
cd /home/j00808874/memcache