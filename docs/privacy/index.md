# Privacy Policy

Last updated: December 27, 2026

Loopy is designed to keep user data on the user’s device whenever possible. Most data created or imported in Loopy is stored locally. Selected data may also be backed up to iCloud, exported, shared, or sent to external websites and services as described below.

This Privacy Policy explains how Loopy handles data. External websites and services opened through Loopy are governed by their own privacy policies.

For the optional AI study assistant, see Section 4.1 for what can leave your device and how to turn off sharing with an AI provider.

## 1. Information Collected by the Developer

Loopy does not require account registration.

The developer does not operate a server to collect or store your learning content, browsing history, recordings, or imported files. Supported iCloud backups are stored through Apple’s services, as described in Section 6.

The current version of Loopy does not use advertising identifiers, cross-app tracking, or developer-operated analytics services. The developer does not sell or rent user data.

When you voluntarily contact the developer by email, your email address and the information included in that communication may be used to respond to your inquiry or provide support.

## 2. Data Stored on the Device

Loopy may store the following types of data on your device.

- Imported or user-created video, audio, subtitle, text, and related learning files.
- File metadata, playback positions, time spots, learning boards, playback records, and other learning activity.
- Saved words and sentences, dictionary and translation history, meanings, examples, tags, notes, and memorization states.
- Browser bookmarks, browsing history, saved tabs, downloads, cookies, cache, and other website data managed by WebKit.
- Shadowing recordings and related recording metadata.
- AI conversations, including questions, answers, timestamps, model information, and quiz questions and answer keys when available.
- Study reminders, including titles, dates, repetition settings, and any linked words, examples, or media references.
- AI preferences, provider permissions, available and recently used models, and local API request counts.
- OCR results, generated subtitles, translations, speech-recognition results, and waveform-analysis data.
- App settings, preferences, and downloaded model files.
- Purchase and subscription access status, trial eligibility, trial-use records, and promotional offer status.

Loopy uses information provided by Apple’s StoreKit to verify Pro access, restore purchases, and determine trial and promotional eligibility. This information may include product and transaction identifiers, purchase and expiration dates, subscription renewal status, offer-code information, refund or revocation status, and original app acquisition information.

Access status may be maintained on your device. Trial-use records may be stored in secure device storage to prevent repeated use of a previously activated trial.

App Store payments, subscription billing, and offer-code redemption are handled by Apple. Loopy does not directly receive or store full payment-card information. These purchase checks do not send your learning content or imported files to the developer.

## 3. Device Permissions and Access

Loopy may request the following permissions when you use a related feature.

- **Microphone** for shadowing recordings and spoken questions to the AI study assistant.
- **Speech recognition** to convert spoken questions to text on supported devices.
- **Notifications** to deliver study reminders scheduled on the device.
- **Local Network** for transferring files from a computer or another device over the same Wi-Fi network.
- **Photo Library Add Access** for saving images you select or create to the Photos app. Loopy does not request unrestricted access to the user’s photo library for this purpose.
- **Files and Documents** for opening, importing, managing, exporting, or creating files and backups you select.

Permissions can be managed through the device’s Settings app where supported. Disabling a permission may prevent the related feature from working.

Loopy does not use the camera in the current version.

## 4. OCR, Translation, and Speech Recognition

Loopy may use Apple platform features, including Vision and Translation, to recognize or translate text from subtitles, selected video frames, web page snapshots, or text selected by the user.

Some language resources may be downloaded or managed by iOS according to Apple’s policies and device settings.

Loopy may also download model files from Hugging Face. Model downloads may send ordinary network request information, such as an IP address, to the download provider.

After the required models have been downloaded, supported speech-recognition, subtitle-generation, and waveform-analysis processing is performed locally on the device. Loopy does not upload the user’s audio, video, or recordings to Hugging Face for this processing.

Generated results are stored locally unless supported data is included in a backup or the user exports, shares, or sends the results to an external service.

## 4.1. AI Study Assistant (Beta)

### Choosing how a question is handled

Loopy can handle some requests directly on your device. On supported devices, you can also use an Apple language model that runs on the device. The on-device model processes the question locally. Opening a website or using another online feature may still contact that service.

Where permitted, you can connect an external model from Google (Gemini), OpenAI, or Anthropic (Claude). Loopy sends requests directly from your device to the selected provider over HTTPS. Each provider processes requests under the terms that apply to your API account.

### Connecting a provider

When you register a key or check the connection, Loopy uses the key to request a list of available models from that provider. This can happen **before you select a model**. The connection check does not include your study questions or learning records. The provider receives the credential for authentication and can receive connection information such as your IP address. Google requests also include Loopy’s iOS app identifier.

After a successful registration, Loopy saves the key in the iOS Keychain with access limited to this device while it is unlocked. Loopy uses the key to authenticate requests to that provider. If you tap the paste button, Loopy reads the current clipboard text to fill the key field.

### Sending a question

Before you first select an external provider for chat, Loopy identifies the provider, explains what may be sent, and asks for your permission. Your permission is saved for that provider. Once you agree, later questions using that provider may send context automatically without a separate prompt for each item. One question may involve several requests to interpret it, retrieve relevant information from Loopy, and prepare or refine the answer.

Depending on the question, selected model, and screen, the provider may receive the following information.

- **Conversation.** Your question, including text recognized from speech, recent exchanges, and relevant earlier messages from the same chat. A follow-up may include a previous answer or parts of it.
- **Screen and language.** The type of screen you are using, language preference, date and local time, selected calendar date, selected word, and current subtitle. Loopy sends these details as text. The request does not include a screenshot.
- **Study records.** Relevant words or sentences, meanings, example sentences, notebook or tag names, dates, memorization status, and information about prior results.
- **Media and viewing activity.** Relevant video titles, subtitle lines or excerpts, information about the subtitle source, and viewing records such as dates and study durations. A summary of a long video may use selected passages without including every subtitle.
- **Request details.** The model you use, instructions for the task, and information about available app functions. The provider may also receive technical information needed to process, secure, or account for the request.

The current assistant uses text for these requests. It does not attach your original audio, recording, video, image, or document files. Text from those sources can still be included. For example, asking about a line in a video may send that subtitle and nearby lines. Text you enter yourself can include personal information, links, or other details.

### Voice input and reminders

For voice questions, Loopy requires on-device speech recognition. When recognition finishes, including after a pause, Loopy can submit the recognized text automatically. If you have selected an external provider, the text and relevant context can then be sent under the same permission as a typed question. Avoid speaking private information or other people’s conversations into the microphone.

Study reminders are saved on the device. When notifications are allowed, Loopy asks iOS to schedule local notifications. The reminder title may appear on your Lock Screen or in notification previews. If an external model helps interpret a reminder request, that request and relevant context may be sent to the provider.

### Provider use and your choices

Providers may process requests and responses to operate their services, apply account limits, prevent abuse, and meet legal obligations. Retention, human review, and use for product improvement vary by service, billing status, region, and account settings. See the provider links in Section 8.

**Google’s unpaid services require special care.** Where Google’s unpaid-service data terms apply, Google uses inputs and outputs to improve products and models, and human reviewers may read them. Do not submit personal, sensitive, or confidential information under those terms. This includes information in the surrounding chat and study materials. If you cannot share that context, use the on-device option where available or avoid external AI.

To stop future chat requests to a provider, stop using its models. To withdraw the permission saved in Loopy, delete that provider’s key in AI settings. This removes the saved key and the corresponding permission on this device. It does not revoke the key at the provider, erase existing chats, or delete data already sent. You can revoke the key or manage the account directly with the provider. Section 7 explains how to remove local data.

## 5. Browser and External Websites

Opening an AI website in the browser is separate from connecting an API account in Section 4.1. Websites you visit through links in AI answers can also receive information when you open them.

Loopy includes a browser and web lookup features that allow users to open external websites, dictionaries, translation services, search engines, video-expression services, AI services, and custom URLs.

When the user selects an external provider, Loopy may send the selected word, sentence, example, search query, or user-configured prompt to that provider as part of the requested web address or web page interaction.

You can use these features with a range of services.

- Dictionary and translation websites.
- Search engines and image search services.
- YouGlish, Yarn, PlayPhrase, and similar services.
- ChatGPT, Gemini, and other websites selected by the user.
- Custom websites or URLs added by the user.

Loading a web page, including a preset or restored browser tab, may send ordinary web request information to that website.

External services may receive the user’s IP address, cookies, login state, browser information, search terms, prompts, or other submitted content. They may also display advertisements, use trackers, or store website data according to their own privacy policies.

Loopy does not control the privacy practices, content, security, or availability of external websites.

Loopy may request website icons through Google’s favicon service. When this occurs, the domain or host of the website and ordinary network request information may be sent to Google.

When web media or subtitle features are used, Loopy may request subtitle, caption, media, or related metadata URLs required to provide playback and learning features.

Cookies, cache, login sessions, and other website data may be stored locally by WebKit until the user clears that data, the website removes it, or the app is deleted.

## 6. Backups, iCloud, and Sharing

Loopy supports backup-file export and iCloud backup and restoration for selected app data.

When iCloud is available, supported backup data may be uploaded to private iCloud storage associated with the user’s Apple Account. Automatic backup is enabled by default and can be turned off in Settings → Data Management → iCloud Backup. Users can also create, restore, and delete backups from that screen.

The following data may be included depending on the backup method and supported features.

- Saved words and sentences.
- Dictionary and translation history.
- Vocabulary tags and memorization information.
- Selected learning and web playback records.
- Browser bookmarks and browser history.

Backup metadata, such as the device name, device or installation identifier, and backup date, may also be stored to organize backups and support restoration.

The current backup format does not include original video, audio, or subtitle files, learning boards, shadowing recording files, downloaded models, cookies, or cache.

Loopy’s own backup-file and iCloud backup formats do not include the assistant’s chat archive, study reminder list, or saved API keys. This describes Loopy’s backup features. Device-level backups and copies that you create separately are managed outside those features.

iCloud backups are saved restore points and do not continuously synchronize all app data between devices. Backup availability depends on iCloud settings, storage, network connectivity, and operating-system conditions.

When users export or share a backup file, they choose its destination through the iOS system interface. Files may be stored in the Files app or another selected app or service.

Data stored in iCloud or another external destination is subject to that provider’s applicable settings and privacy policy.

## 7. Data Retention and Deletion

Local app data is generally retained until the user deletes it, clears the relevant data, or removes the app.

You can delete individual messages or chats, or clear your chat history in Loopy. Delete reminders separately in the reminder list. Turning off notifications does not erase saved reminders. A message or reminder that repeats an earlier item may still contain a copy of its text.

Removing a chat or key from Loopy does not send a deletion request to the AI provider. The provider may retain inputs, responses, and service logs under its own rules. Use its account controls or contact it about access or deletion. If you plan to uninstall Loopy, remove any saved keys first. Uninstalling the app is not a reliable way to revoke credentials.

Deleting the app generally removes data stored inside its local container. The following items may remain after deletion.

- Files exported to the Files or Photos app.
- ICloud backups and backup files exported outside Loopy.
- Copies shared with another app or person.
- Trial-use records stored in secure device storage.
- Purchase records maintained by Apple.
- Account activity or content stored by external websites and services.

Users can turn off automatic iCloud backup and delete existing Loopy iCloud backups from Settings → Data Management → iCloud Backup. Turning off automatic backup does not itself delete existing backups.

Trial-use records may remain after app deletion to prevent a previously used trial from restarting after reinstallation.

Deleting a record or file in Loopy does not necessarily remove earlier backups, exported copies, or copies held by external services. Those copies may need to be deleted separately.

For questions about data handling or deletion of support correspondence, contact the developer using the email address below. The developer cannot directly delete data stored solely on your device or in accounts controlled by you or an external provider.

## 8. Third-Party Services

Depending on the features you use, Loopy may interact with Apple, Google, OpenAI, Anthropic, Hugging Face, and other external services. API-specific terms and data controls may differ from those for a provider’s consumer website.

The following links explain how the providers handle information.

- [Apple Privacy Policy](https://www.apple.com/legal/privacy/)
- [Google Privacy Policy](https://policies.google.com/privacy) and [Gemini API terms and data use](https://ai.google.dev/gemini-api/terms)
- [OpenAI Privacy Policy](https://openai.com/policies/privacy-policy/) and [OpenAI API data controls](https://developers.openai.com/api/docs/guides/your-data)
- [Anthropic Privacy Policy](https://www.anthropic.com/legal/privacy), [Commercial Terms](https://www.anthropic.com/legal/commercial-terms), and [API data retention](https://privacy.claude.com/en/articles/7996866-how-long-do-you-store-my-organization-s-data)
- [Hugging Face Privacy Policy](https://huggingface.co/privacy)

Users should review the privacy policy of any external website or service they use through Loopy.

## 9. Security

Loopy is designed to minimize unnecessary transmission of user data. Learning data is primarily stored on the device, with supported iCloud backups and external-service interactions described in this policy.

However, no method of electronic storage or internet transmission can be guaranteed to be completely secure. Users are responsible for protecting access to their device, Apple Account, external website accounts, exported files, and backup files.

## 10. Changes to This Policy

This Privacy Policy may be updated when Loopy’s features, data practices, third-party services, or legal requirements change.

The latest version will be published at the Privacy Policy URL associated with Loopy, with an updated revision date. Additional notice or consent will be provided where required.

## 11. Contact

Please contact the developer with questions about this Privacy Policy.

[ktestktestk26@gmail.com](mailto:ktestktestk26@gmail.com)
