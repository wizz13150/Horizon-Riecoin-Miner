#pragma once
#include <QJsonObject>
#include <QJsonArray>
// Scientific extension metadata never changes the network's prime_count.
// This validates provenance/shape, not primality in the UI thread.
inline int riecoinScienceDisplayClass(const QJsonObject& proof) {
    const int network=proof.value("prime_count").toInt();
    if(network!=7)return network;
    const int length=proof.value("strict_science_length").toInt();
    if((length!=8&&length!=9)||!proof.value("strict_science_q7_replayed").toBool()||
       proof.value("strict_science_verifier").toString()!="gmp_probab_prime_64_rare_tail"||
       proof.value("strict_science_scope").toString()!="independent_probable_prime_replay_not_certificate")return 7;
    const QJsonArray offsets=proof.value("offsets").toArray();
    const bool mirror=offsets==QJsonArray{0,2,8,12,14,18,20};
    if(!mirror&&offsets!=QJsonArray{0,2,6,8,12,18,20})return 7;
    const QJsonArray expected=mirror?(length==8?QJsonArray{-6,0,2,8,12,14,18,20}:QJsonArray{-10,-6,0,2,8,12,14,18,20}):
        (length==8?QJsonArray{0,2,6,8,12,18,20,26}:QJsonArray{0,2,6,8,12,18,20,26,30});
    return proof.value("strict_science_offsets").toArray()==expected?length:7;
}
