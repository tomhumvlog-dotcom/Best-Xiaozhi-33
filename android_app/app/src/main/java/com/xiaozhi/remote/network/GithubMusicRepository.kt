package com.xiaozhi.remote.network

import com.xiaozhi.remote.data.MusicTrack
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import okhttp3.OkHttpClient
import okhttp3.Request
import org.json.JSONObject
import java.util.concurrent.TimeUnit

class GithubMusicRepository {
    private val httpClient = OkHttpClient.Builder()
        .connectTimeout(10, TimeUnit.SECONDS)
        .readTimeout(15, TimeUnit.SECONDS)
        .build()

    suspend fun fetchTracks(): Result<List<MusicTrack>> = withContext(Dispatchers.IO) {
        runCatching {
            val request = Request.Builder()
                .url(GITHUB_TREE_URL)
                .header("Accept", "application/vnd.github+json")
                .build()

            httpClient.newCall(request).execute().use { response ->
                if (!response.isSuccessful) {
                    error("HTTP ${response.code}")
                }
                val body = response.body?.string() ?: error("Empty response")
                val root = JSONObject(body)
                val tree = root.optJSONArray("tree") ?: return@use emptyList()

                buildList {
                    for (i in 0 until tree.length()) {
                        val item = tree.optJSONObject(i) ?: continue
                        val path = item.optString("path", "")
                        if (path.endsWith(".ogg", ignoreCase = true) ||
                            path.endsWith(".opus", ignoreCase = true)
                        ) {
                            add(
                                MusicTrack(
                                    path = path,
                                    rawUrl = "$RAW_BASE_URL$path"
                                )
                            )
                        }
                    }
                }
            }
        }
    }

    companion object {
        private const val GITHUB_TREE_URL =
            "https://api.github.com/repos/tomhumvlog-dotcom/xiaozhi-music/git/trees/main?recursive=1"
        private const val RAW_BASE_URL =
            "https://raw.githubusercontent.com/tomhumvlog-dotcom/xiaozhi-music/main/"
    }
}
