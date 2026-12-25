cd /ifs/jre/bin
./j9 -jcl:foun11 -Xint -noverify -Xmca16k -Xmco16k -Xmoi0 -Xmn10m -Xmo50m -Xmx60m -Xmso1m -Xss512K -Xgcpolicy:gencon -Dcom.ibm.oti.vm.bootstrap.library.path=/ifs/jre/bin:/proc/boot -Djava.home=/ifs/jre -Xbootclasspath:/dev/shmem/lsd.jxe -version 2>&1
echo "J9 rc=$?"
