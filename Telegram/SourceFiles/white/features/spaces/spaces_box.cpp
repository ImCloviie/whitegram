// This file is part of Whitegram Desktop, based on AyuGram for Desktop.
// Copyright @Radolyn, 2026
#include "white/features/spaces/spaces_box.h"

#include "base/openssl_help.h"
#include "core/application.h"
#include "lang/lang_hardcoded.h"
#include "lang/lang_keys.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "settings/settings_common.h"
#include "storage/storage_domain.h"
#include "ui/boxes/confirm_box.h"
#include "ui/layers/generic_box.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields/password_input.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "white/features/spaces/spaces.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"

namespace WhiteFeatures::Spaces {
namespace {

[[nodiscard]] not_null<Ui::PasswordInput*> AddField(
		not_null<Ui::GenericBox*> box,
		rpl::producer<QString> placeholder) {
	const auto &st = st::settingLocalPasscodeInputField;
	const auto wrap = box->addRow(object_ptr<Ui::RpWidget>(box));
	wrap->resize(wrap->width(), st.heightMin);
	const auto field = Ui::CreateChild<Ui::PasswordInput>(
		wrap,
		st,
		std::move(placeholder));
	wrap->widthValue() | rpl::on_next([=](int width) {
		field->moveToLeft((width - field->width()) / 2, 0);
	}, wrap->lifetime());
	return field;
}

void CreateBox(
		not_null<Ui::GenericBox*> box,
		not_null<Window::SessionController*> controller) {
	box->setTitle(rpl::single(Tr(u"Новое пространство"_q, u"New space"_q)));
	box->addRow(object_ptr<Ui::FlatLabel>(
		box,
		Tr(
			u"Этот пароль на экране блокировки откроет пустое пространство "
			"со своими аккаунтами и настройками. Пароль нельзя восстановить: "
			"если нажать «Выйти» на экране блокировки после запуска, "
			"сотрутся все пространства."_q,
			u"This passcode opens an empty space with its own accounts and "
			"settings on the lock screen. It can't be recovered: pressing "
			"\"Log out\" on the lock screen after a start erases all the "
			"spaces."_q),
		st::boxLabel));
	const auto first = AddField(box, tr::lng_passcode_enter_first());
	const auto second = AddField(box, tr::lng_passcode_confirm_new());
	const auto error = box->addRow(
		object_ptr<Ui::FlatLabel>(
			box,
			QString(),
			st::settingLocalPasscodeError),
		style::al_top);
	error->hide();

	const auto busy = box->lifetime().make_state<bool>(false);
	const auto setBusy = [=](bool value) {
		*busy = value;
		first->setDisabled(value);
		second->setDisabled(value);
	};
	const auto fail = [=](
			not_null<Ui::PasswordInput*> field,
			const QString &text) {
		setBusy(false);
		field->setFocus();
		field->showError();
		error->setText(text);
		error->show();
	};
	const auto save = [=] {
		if (*busy) {
			return;
		} else if (first->text().isEmpty()) {
			first->setFocus();
			first->showError();
			return;
		} else if (first->text() != second->text()) {
			fail(second, tr::lng_passcode_differ(tr::now));
			return;
		}
		setBusy(true);
		error->hide();
		auto utf8 = first->text().toUtf8();
		const auto cleanse = gsl::finally([&] {
			OPENSSL_cleanse(utf8.data(), utf8.size());
		});
		Storage::DeriveOnWorker(
			Core::App().domain().local().prepareNewProfile(utf8),
			crl::guard(box, [=](Storage::PasscodeDerivation &&derived) {
				using Result = Storage::SetPasscodeResult;
				const auto folder = NewFolder();
				const auto result = Core::App().domain().local().createProfile(
					folder,
					std::move(derived));
				if (result == Result::Taken) {
					fail(first, TakenText());
					return;
				} else if (result != Result::Success) {
					if (QFileInfo::exists(folder) && !Remove(folder)) {
						LOG(("App Error: could not remove a failed profile."));
					}
					fail(first, Lang::Hard::SecureSaveError());
					return;
				}
				controller->showToast(Tr(
					u"Готово. Заблокируй Whitegram и введи новый пароль."_q,
					u"Done. Lock Whitegram and enter the new passcode."_q));
				box->closeBox();
			}));
	};
	QObject::connect(first, &Ui::MaskedInputField::submitted, [=] {
		second->setFocus();
	});
	QObject::connect(second, &Ui::MaskedInputField::submitted, save);
	for (const auto field : { first, second }) {
		QObject::connect(field, &Ui::MaskedInputField::changed, [=] {
			error->hide();
		});
	}
	box->setFocusCallback([=] { first->setFocusFast(); });
	box->addButton(tr::lng_settings_save(), save);
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
}

void ConfirmRemove(
		not_null<Window::SessionController*> controller,
		const Space &space) {
	const auto folder = space.folder;
	const auto weak = base::make_weak(controller);
	controller->show(Ui::MakeConfirmBox({
		.text = Tr(
			u"Удалить пространство? Его аккаунты, настройки и пространства, "
			"созданные внутри него, сотрутся с этого компьютера. "
			"Вернуть их нельзя."_q,
			u"Delete this space? Its accounts, settings and the spaces "
			"created inside it will be erased from this computer. "
			"This can't be undone."_q),
		.confirmed = [=](Fn<void()> close) {
			close();
			// The cache may hold thousands of files.
			crl::async([=] {
				const auto removed = Remove(folder);
				crl::on_main([=] {
					if (const auto strong = weak.get()) {
						strong->showToast(removed
							? Tr(u"Пространство удалено."_q, u"Space deleted."_q)
							: Tr(
								u"Пространство удалено. Остатки файлов "
								"сотрутся при следующем запуске."_q,
								u"Space deleted. The remaining files will be "
								"erased on the next start."_q));
					}
				});
			});
		},
		.confirmText = tr::lng_box_delete(),
		.confirmStyle = &st::attentionBoxButton,
	}));
}

void ListBox(
		not_null<Ui::GenericBox*> box,
		not_null<Window::SessionController*> controller) {
	box->setTitle(rpl::single(Tr(u"Пространства"_q, u"Spaces"_q)));
	box->addRow(object_ptr<Ui::FlatLabel>(
		box,
		Tr(
			u"У каждого пространства свой пароль, свои аккаунты и свой ключ "
			"шифрования. Какое откроется, решает пароль на экране "
			"блокировки. Аккаунты закрытых пространств не подключены."_q,
			u"Every space has its own passcode, accounts and encryption key. "
			"The passcode typed on the lock screen decides which one opens. "
			"Accounts of the closed spaces are not connected."_q),
		st::boxLabel));
	const auto content = box->verticalLayout();
	Ui::AddSkip(content);
	for (const auto &space : Children()) {
		Settings::AddButtonWithIcon(
			content,
			rpl::single(Tr(u"Создано "_q, u"Created "_q)
				+ langDateTime(space.created)),
			st::settingsButton,
			{ &st::menuIconDelete }
		)->setClickedCallback([=] {
			box->closeBox();
			ConfirmRemove(controller, space);
		});
	}
	Settings::AddButtonWithIcon(
		content,
		rpl::single(Tr(u"Создать пространство"_q, u"Create a space"_q)),
		st::settingsButton,
		{ &st::menuIconAdd }
	)->setClickedCallback([=] {
		box->closeBox();
		controller->show(Box(CreateBox, controller));
	});
	box->addButton(tr::lng_close(), [=] { box->closeBox(); });
}

} // namespace

void ShowBox(not_null<Window::SessionController*> controller) {
	controller->show(Box(ListBox, controller));
}

} // namespace WhiteFeatures::Spaces
